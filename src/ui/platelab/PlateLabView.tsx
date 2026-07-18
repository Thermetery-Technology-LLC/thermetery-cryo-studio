/**
 * Plate lab: CAD cold-plate import + voxel FDM sim front-end.
 * Layout: left control column | center 3D viewport | right load-map editor + results.
 */
import './platelab.css';
import ControlsPanel from './ControlsPanel';
import LoadMapEditor from './LoadMapEditor';
import MeshPanel from './MeshPanel';
import ResultsPanel from './ResultsPanel';
import SliceView from './SliceView';
import Viewport3D from './Viewport3D';

export default function PlateLabView() {
  return (
    <div className="platelab">
      <div className="platelab-col platelab-left">
        <MeshPanel />
        <ControlsPanel />
      </div>
      <div className="platelab-center">
        <Viewport3D />
        <SliceView />
      </div>
      <div className="platelab-col platelab-right">
        <LoadMapEditor />
        <ResultsPanel />
      </div>
    </div>
  );
}
