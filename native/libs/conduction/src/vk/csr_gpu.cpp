#include "csr_gpu.hpp"
#include "context.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#include <stdexcept>
namespace cryo::conduction::vk {
namespace {
using namespace adaptive;
constexpr size_t chunkSize=10;
constexpr uint64_t bufferBudget=512ULL*1024*1024;
constexpr VkDeviceSize partBytes=2*kNGroups*sizeof(double),scalarBytes=8*sizeof(double);
uint64_t workingBytes(size_t n,size_t nnz) {
  // Called only after 32-bit index admission, so these products fit uint64_t.
  const uint64_t vector=n*sizeof(double),rows=(n+1)*sizeof(uint32_t);
  const uint64_t columns=nnz*sizeof(uint32_t),values=nnz*sizeof(double);
  // Device vectors/CSR/partials/scalars/dummy, upload/readback and host diagonal.
  return 11*vector+2*rows+2*columns+2*values+partBytes+2*scalarBytes+8;
}
void barrier(const CgContext& ctx,VkCommandBuffer cb) {
  VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,
      VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_TRANSFER_WRITE_BIT,
      VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT};
  ctx.fn().vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&memory,0,nullptr,0,nullptr);
}
double norm(const std::vector<double>& values) {
  // Host audit has a fixed reduction tree, independent of device/CPU thread count.
  std::array<double,256> partial{};const size_t width=(values.size()+255)/256;
  for(size_t block=0;block<256;++block)
    for(size_t i=std::min(block*width,values.size());i<std::min((block+1)*width,values.size());++i)
      partial[block]=std::hypot(partial[block],values[i]);
  for(size_t step=128;step;step/=2)for(size_t i=0;i<step;++i)partial[i]=std::hypot(partial[i],partial[i+step]);
  return partial[0];
}
struct Arena {
  std::array<GpuBuffer,13> buffers{};
  GpuBuffer upload{},readback{};
  std::array<VkCommandBuffer,5> commands{}; // init, fixed10, fixed1, true audit, restart
  size_t n{0},nnz{0};
};
class Executor final:public DiffusionExecutionBackend {
 public:
  explicit Executor(const std::string& preferredDeviceId) : preferredDeviceId_(preferredDeviceId) {}
  ~Executor() override {clearArena();}
  DiffusionLinearResult solve(const DiffusionCsr& matrix,const DiffusionLimits& limits,double target,
      const std::function<bool()>& cancelled) override {
    std::lock_guard<std::mutex> lock(mutex_);
    DiffusionLinearResult result;
    const auto fail=[&](DiffusionStatus status,const std::string& message) {
      result.status=status;result.message=message;result.freeTemperature.clear();return result;
    };
    const auto stop=[&]{return cancelled&&cancelled();};
    try {
      if(stop())return fail(DiffusionStatus::Cancelled,"Adaptive CSR GPU solve cancelled before setup.");
      const size_t n=matrix.rhs.size(),nnz=matrix.values.size();
      if(!n || n>static_cast<size_t>(std::numeric_limits<int32_t>::max()) || nnz>UINT32_MAX ||
          n>limits.maxDofs || nnz>limits.maxNonzeros)
        return fail(DiffusionStatus::BudgetExceeded,"Adaptive CSR GPU index/DOF/nonzero budget exceeded.");
      if(matrix.rowOffsets.size()!=n+1 || matrix.columns.size()!=nnz || matrix.rowOffsets.front()!=0 ||
          matrix.rowOffsets.back()!=nnz || !std::isfinite(target) || target<0 || !limits.maxIterations)
        return fail(DiffusionStatus::Invalid,"Invalid Adaptive CSR GPU dimensions or stopping target.");
      if(workingBytes(n,nnz)>bufferBudget)
        return fail(DiffusionStatus::AllocationFailed,"Adaptive CSR GPU working-buffer budget exceeds 512 MiB; CPU fallback is required.");
      const double gpuTarget=target*.5; // internal margin; caller/host acceptance is never relaxed
      std::vector<double> diagonal(n);
      for(size_t i=0;i<n;++i) {
        if(stop())return fail(DiffusionStatus::Cancelled,"Adaptive CSR GPU validation cancelled.");
        if(!std::isfinite(matrix.rhs[i]) || matrix.rowOffsets[i]>matrix.rowOffsets[i+1] || matrix.rowOffsets[i+1]>nnz)
          return fail(DiffusionStatus::Invalid,"Malformed Adaptive CSR GPU row.");
        bool found=false;
        for(size_t k=matrix.rowOffsets[i];k<matrix.rowOffsets[i+1];++k) {
          const size_t col=matrix.columns[k];
          if(col>=n || !std::isfinite(matrix.values[k]) ||
              (k>matrix.rowOffsets[i] && col<=matrix.columns[k-1]))
            return fail(DiffusionStatus::Invalid,"Adaptive CSR GPU requires finite canonical unique sorted rows.");
          if(col==i){diagonal[i]=matrix.values[k];found=true;}
        }
        if(!found || !(diagonal[i]>0))return fail(DiffusionStatus::Invalid,"Adaptive CSR GPU requires a positive Jacobi diagonal.");
      }
      // PCG requires symmetry. Positive definiteness is the producer's contract and is also
      // guarded by positive finite device curvature, never assumed for an arbitrary CSR payload.
      for(size_t i=0;i<n;++i)for(size_t k=matrix.rowOffsets[i];k<matrix.rowOffsets[i+1];++k) {
        const size_t j=matrix.columns[k];
        const auto first=matrix.columns.begin()+static_cast<ptrdiff_t>(matrix.rowOffsets[j]);
        const auto last=matrix.columns.begin()+static_cast<ptrdiff_t>(matrix.rowOffsets[j+1]);
        const auto reverse=std::lower_bound(first,last,i);
        if(reverse==last || *reverse!=i || matrix.values[static_cast<size_t>(reverse-matrix.columns.begin())]!=matrix.values[k])
          return fail(DiffusionStatus::Invalid,"Adaptive CSR GPU requires an explicitly symmetric matrix.");
      }
      if(!context_ && !unavailable_.empty())return fail(DiffusionStatus::NotConverged,unavailable_);
      if(!context_) {
        context_ = CgContext::createCsr(unavailable_, {}, preferredDeviceId_);
        if (!context_) {
          const std::string requested = preferredDeviceId_.empty() ? "" : " (requested device " + preferredDeviceId_ + ")";
          unavailable_ = "Adaptive CSR GPU unavailable" + requested + ": " + unavailable_;
          return fail(DiffusionStatus::NotConverged, unavailable_);
        }
        VkDescriptorSetAllocateInfo info{};info.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        const auto layout=context_->descriptorSetLayout();info.descriptorPool=context_->descriptorPool();
        info.descriptorSetCount=1;info.pSetLayouts=&layout;
        if(context_->fn().vkAllocateDescriptorSets(context_->device(),&info,&set_)!=VK_SUCCESS) {
          context_.reset();unavailable_="Adaptive CSR GPU descriptor allocation failed.";
          return fail(DiffusionStatus::AllocationFailed,unavailable_);
        }
      }
      result.deviceName=context_->deviceName();
      if(stop())return fail(DiffusionStatus::Cancelled,"Adaptive CSR GPU setup cancelled.");
      std::string error;
      if(!ensureArena(n,nnz,error))return fail(DiffusionStatus::AllocationFailed,error);
      upload(matrix,diagonal);
      if(context_->submitAndWait(arena_.commands[0])!=VK_SUCCESS)
        return fail(DiffusionStatus::NotConverged,"Adaptive CSR GPU initialization submission failed.");
      auto scalars=readScalars();
      size_t iterations=0;
      for(;;) {
        result.iterations=iterations;
        if(stop())return fail(DiffusionStatus::Cancelled,"Adaptive CSR GPU cancelled between fixed chunks.");
        if(!std::isfinite(scalars[5]) || scalars[5]<0 || !std::isfinite(scalars[7]) || scalars[7]!=0)
          return fail(DiffusionStatus::NotConverged,"Adaptive CSR GPU lost positive finite PCG curvature/residual.");
        if(std::sqrt(scalars[5])<=gpuTarget || iterations==limits.maxIterations) {
          if(context_->submitAndWait(arena_.commands[3])!=VK_SUCCESS)
            return fail(DiffusionStatus::NotConverged,"Adaptive CSR GPU true-residual submission failed.");
          scalars=readScalars();result.residual=std::sqrt(scalars[5]);
          if(!std::isfinite(result.residual))return fail(DiffusionStatus::NotConverged,"Adaptive CSR GPU true residual is nonfinite.");
          if(result.residual<=gpuTarget) {
            std::vector<double> candidate(n),residual(n);
            std::memcpy(candidate.data(),arena_.readback.mapped,n*sizeof(double));
            for(size_t i=0;i<n;++i) {
              if(!std::isfinite(candidate[i]))return fail(DiffusionStatus::NotConverged,"Adaptive CSR GPU solution is nonfinite.");
              double ax=0;for(size_t k=matrix.rowOffsets[i];k<matrix.rowOffsets[i+1];++k)ax+=matrix.values[k]*candidate[matrix.columns[k]];
              residual[i]=matrix.rhs[i]-ax;
            }
            const double hostResidual=norm(residual);
            if(std::isfinite(hostResidual)&&hostResidual<=gpuTarget) {
              if(stop())return fail(DiffusionStatus::Cancelled,"Adaptive CSR GPU cancelled before publication.");
              result.status=DiffusionStatus::Complete;result.residual=std::max(result.residual,hostResidual);
              result.freeTemperature=std::move(candidate);return result;
            }
            // Device squared reductions may underflow for a representable tiny residual.
            // A zero device norm cannot supply a useful restart direction in that case.
            if(result.residual==0) {
              result.residual=hostResidual;
              return fail(DiffusionStatus::NotConverged,"Adaptive CSR GPU residual underflow failed the scaled host audit; CPU fallback is required.");
            }
          }
          if(iterations==limits.maxIterations)
            return fail(DiffusionStatus::NotConverged,"Adaptive CSR GPU true residual did not meet the requested target within its iteration budget.");
          // True-residual replacement/restart, using only remaining authored iterations.
          if(context_->submitAndWait(arena_.commands[4])!=VK_SUCCESS)
            return fail(DiffusionStatus::NotConverged,"Adaptive CSR GPU residual-restart submission failed.");
        }
        const size_t count=limits.maxIterations-iterations>=chunkSize?chunkSize:1;
        if(context_->submitAndWait(arena_.commands[count==chunkSize?1:2])!=VK_SUCCESS)
          return fail(DiffusionStatus::NotConverged,"Adaptive CSR GPU PCG submission failed.");
        iterations+=count;scalars=readScalars();
      }
    } catch(const std::bad_alloc&) {return fail(DiffusionStatus::AllocationFailed,"Adaptive CSR GPU host allocation failed.");}
      catch(const std::length_error&) {return fail(DiffusionStatus::AllocationFailed,"Adaptive CSR GPU container limit exceeded.");}
  }
 private:
  std::mutex mutex_;
  std::unique_ptr<CgContext> context_;
  std::string preferredDeviceId_;
  std::string unavailable_;
  VkDescriptorSet set_{VK_NULL_HANDLE};
  Arena arena_;
  void clearArena() {
    if(!context_)return;
    for(auto command:arena_.commands)if(command)context_->fn().vkFreeCommandBuffers(context_->device(),context_->commandPool(),1,&command);
    for(auto& buffer:arena_.buffers)context_->destroyBuffer(buffer);
    context_->destroyBuffer(arena_.upload);context_->destroyBuffer(arena_.readback);arena_=Arena{};
  }
  std::array<double,8> readScalars() {
    vmaInvalidateAllocation(context_->allocator(),arena_.readback.allocation,0,VK_WHOLE_SIZE);
    std::array<double,8> scalars{};
    std::memcpy(scalars.data(),static_cast<const char*>(arena_.readback.mapped)+arena_.n*sizeof(double),scalarBytes);
    return scalars;
  }
  void dispatch(VkCommandBuffer command,CgKernel kernel,uint32_t mode=0,uint32_t dstA=0,uint32_t dstB=0) {
    const CgPush push{static_cast<uint32_t>(arena_.n),mode,dstA,dstB};
    context_->fn().vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,context_->pipeline(kernel));
    context_->fn().vkCmdPushConstants(command,context_->pipelineLayout(),VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(push),&push);
    const bool scalar=kernel==CgKernel::CsrScalar||kernel==CgKernel::Dot2;
    context_->fn().vkCmdDispatch(command,scalar?1:kNGroups,1,1);barrier(*context_,command);
  }
  void precondition(VkCommandBuffer command) {
    dispatch(command,CgKernel::PrecondDot1);dispatch(command,CgKernel::Dot2,1,0,5);
  }
  void copyOut(VkCommandBuffer command,bool field) {
    VkBufferCopy scalar{0,arena_.n*sizeof(double),scalarBytes};
    context_->fn().vkCmdCopyBuffer(command,arena_.buffers[9].buffer,arena_.readback.buffer,1,&scalar);
    if(field){VkBufferCopy x{0,0,arena_.n*sizeof(double)};context_->fn().vkCmdCopyBuffer(command,arena_.buffers[0].buffer,arena_.readback.buffer,1,&x);}
  }
  void upload(const DiffusionCsr& matrix,const std::vector<double>& diagonal) {
    char* data=static_cast<char*>(arena_.upload.mapped);size_t offset=0;
    const auto bytes=[&](const void* source,size_t count){std::memcpy(data+offset,source,count);offset+=count;};
    bytes(diagonal.data(),diagonal.size()*sizeof(double));bytes(matrix.rhs.data(),matrix.rhs.size()*sizeof(double));
    for(size_t row:matrix.rowOffsets){const auto value=static_cast<uint32_t>(row);bytes(&value,sizeof(value));}
    for(size_t col:matrix.columns){const auto value=static_cast<uint32_t>(col);bytes(&value,sizeof(value));}
    bytes(matrix.values.data(),matrix.values.size()*sizeof(double));
    vmaFlushAllocation(context_->allocator(),arena_.upload.allocation,0,VK_WHOLE_SIZE);
  }
  bool ensureArena(size_t n,size_t nnz,std::string& error) {
    if(arena_.n==n&&arena_.nnz==nnz)return true;
    clearArena();arena_.n=n;arena_.nnz=nnz;
    const VkDeviceSize vectorBytes=n*sizeof(double),rowBytes=(n+1)*sizeof(uint32_t),colBytes=nnz*sizeof(uint32_t),valueBytes=nnz*sizeof(double);
    const std::array<VkDeviceSize,13> sizes{vectorBytes,vectorBytes,vectorBytes,vectorBytes,vectorBytes,vectorBytes,vectorBytes,rowBytes,partBytes,scalarBytes,8,colBytes,valueBytes};
    const VkDeviceSize uploadBytes=2*vectorBytes+rowBytes+colBytes+valueBytes,readbackBytes=vectorBytes+scalarBytes;
    const uint64_t total=workingBytes(n,nnz);
    for(auto bytes:sizes) {
      if(bytes>context_->maxStorageBufferRange()){error="Adaptive CSR GPU buffer exceeds device maxStorageBufferRange.";clearArena();return false;}
    }
    if(total>bufferBudget){error="Adaptive CSR GPU working-buffer budget exceeds 512 MiB; CPU fallback is required.";clearArena();return false;}
    for(size_t i=0;i<sizes.size();++i)if(!context_->createDeviceBuffer(sizes[i],arena_.buffers[i],error)){clearArena();return false;}
    if(!context_->createHostBuffer(uploadBytes,false,arena_.upload,error)||!context_->createHostBuffer(readbackBytes,true,arena_.readback,error)){clearArena();return false;}
    std::array<VkDescriptorBufferInfo,kNumBindings> info{};std::array<VkWriteDescriptorSet,kNumBindings> writes{};
    for(uint32_t i=0;i<kNumBindings;++i) {
      const auto& buffer=arena_.buffers[i<13?i:10];info[i]={buffer.buffer,0,buffer.size};
      writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;writes[i].dstSet=set_;writes[i].dstBinding=i;
      writes[i].descriptorCount=1;writes[i].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;writes[i].pBufferInfo=&info[i];
    }
    context_->fn().vkUpdateDescriptorSets(context_->device(),kNumBindings,writes.data(),0,nullptr);
    for(auto& command:arena_.commands)if(!(command=context_->allocCommandBuffer())){error="Adaptive CSR GPU command allocation failed.";clearArena();return false;}
    for(size_t which=0;which<arena_.commands.size();++which) {
      const auto command=arena_.commands[which];VkCommandBufferBeginInfo begin{};begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      if(context_->fn().vkBeginCommandBuffer(command,&begin)!=VK_SUCCESS){error="Adaptive CSR GPU command recording failed.";clearArena();return false;}
      context_->fn().vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,context_->pipelineLayout(),0,1,&set_,0,nullptr);
      if(which==0) {
        VkDeviceSize offset=0;
        for(const auto binding:{5,6,7,11,12}){VkBufferCopy copy{offset,0,arena_.buffers[binding].size};context_->fn().vkCmdCopyBuffer(command,arena_.upload.buffer,arena_.buffers[binding].buffer,1,&copy);offset+=copy.size;}
        for(const auto binding:{0,1,2,3,4,9})context_->fn().vkCmdFillBuffer(command,arena_.buffers[binding].buffer,0,VK_WHOLE_SIZE,0);
        barrier(*context_,command);dispatch(command,CgKernel::CsrMatvec);precondition(command);
        dispatch(command,CgKernel::CsrScalar,2);dispatch(command,CgKernel::UpdateP);copyOut(command,false);
      } else if(which==1||which==2) {
        for(size_t step=0;step<(which==1?chunkSize:1);++step) {
          dispatch(command,CgKernel::CsrMatvec,1);dispatch(command,CgKernel::Dot1Pq);dispatch(command,CgKernel::Dot2,0,2);
          dispatch(command,CgKernel::CsrScalar);dispatch(command,CgKernel::UpdateXr);precondition(command);
          dispatch(command,CgKernel::CsrScalar,1);dispatch(command,CgKernel::UpdateP);
        }
        copyOut(command,false);
      } else if(which==3) {dispatch(command,CgKernel::CsrMatvec);precondition(command);copyOut(command,true);}
      else {dispatch(command,CgKernel::CsrScalar,2);dispatch(command,CgKernel::UpdateP);}
      if(context_->fn().vkEndCommandBuffer(command)!=VK_SUCCESS){error="Adaptive CSR GPU command finalization failed.";clearArena();return false;}
    }
    return true;
  }
};
}
std::shared_ptr<adaptive::DiffusionExecutionBackend> makeCsrGpuExecutionBackend(const std::string& preferredDeviceId) {
  return std::make_shared<Executor>(preferredDeviceId);
}
}
