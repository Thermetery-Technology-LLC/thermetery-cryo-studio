// Verify the committed solver binaries, not just GLSL spelling or compiler flags.
// SPIR-V unified grammar: OpDecorate=71, NoContraction=42; floating binary ops below.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

bool check(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  const auto bytes = in.tellg();
  if (bytes < 20 || bytes % 4 != 0) return false;
  std::vector<std::uint32_t> words(static_cast<std::size_t>(bytes) / 4);
  in.seekg(0);
  in.read(reinterpret_cast<char*>(words.data()), static_cast<std::streamsize>(bytes));
  if (!in || words[0] != 0x07230203u) return false;
  std::set<std::uint32_t> precise;
  std::vector<std::uint32_t> arithmetic;
  for (std::size_t i = 5; i < words.size();) {
    const auto count = words[i] >> 16;
    const auto op = words[i] & 0xffffu;
    if (count == 0 || count > words.size() - i) return false;
    if (op == 71u) {  // OpDecorate
      if (count < 3) return false;
      if (words[i + 2] == 42u) precise.insert(words[i + 1]);
    }
    // OpFAdd, OpFSub, OpFMul, OpFDiv, OpFRem, OpFMod.
    if (op == 129u || op == 131u || op == 133u || op == 136u || op == 140u || op == 141u) {
      if (count != 5) return false;
      arithmetic.push_back(words[i + 2]);
    }
    i += count;
  }
  if (arithmetic.empty()) return false;
  for (const auto id : arithmetic) {
    if (!precise.contains(id)) {
      std::cerr << path.filename().string() << ": arithmetic result " << id
                << " lacks NoContraction\n";
      return false;
    }
  }
  return true;
}

int main(int argc, char** argv) {
  try {
    if (argc > 2) return 2;
    const std::filesystem::path root = argc == 2 ? argv[1] : CRYO_SHADER_CONTRACT_DIR;
    std::size_t checked = 0;
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
      const auto name = entry.path().filename().string();
      if (!(name.starts_with("cg_") || name.starts_with("mg_")) ||
          !name.ends_with(".comp.spv")) continue;
      if (!check(entry.path())) {
        std::cerr << "Invalid solver arithmetic contract: " << name << '\n';
        return 1;
      }
      ++checked;
    }
    if (checked == 0) return 1;  // Missing binaries must never look green.
    std::cout << "Checked NoContraction in " << checked << " CG/MG shader binaries\n";
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
