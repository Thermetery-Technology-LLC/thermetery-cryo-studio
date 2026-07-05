/**
 * Renders the active view (builder / workshop / plate lab / results) lazily.
 * The view modules are owned by other agents and code-split here.
 */
import { Component, lazy, Suspense, type ReactNode } from 'react';
import { useAppStore } from '../../store/appStore';
import './layout.css';

const BuilderView = lazy(() => import('../builder/BuilderView'));
const WorkshopView = lazy(() => import('../workshop/WorkshopView'));
const ResultsView = lazy(() => import('../results/ResultsView'));
const PlateLabView = lazy(() => import('../platelab/PlateLabView'));

function ViewLoading() {
  return (
    <div className="view-fallback">
      <span className="spinner spinner-lg" aria-hidden="true" />
      <span>loading module…</span>
    </div>
  );
}

interface BoundaryProps {
  children: ReactNode;
}

interface BoundaryState {
  error: Error | null;
}

/** Keeps a failed lazy chunk (or a view crash) from taking down the shell. */
class ViewErrorBoundary extends Component<BoundaryProps, BoundaryState> {
  state: BoundaryState = { error: null };

  static getDerivedStateFromError(error: Error): BoundaryState {
    return { error };
  }

  render() {
    if (this.state.error) {
      return (
        <div className="view-fallback">
          <div className="panel view-error">
            <h3>This view failed to load</h3>
            <p className="view-error-msg">{this.state.error.message}</p>
            <button type="button" className="btn" onClick={() => this.setState({ error: null })}>
              Retry
            </button>
          </div>
        </div>
      );
    }
    return this.props.children;
  }
}

export default function ViewHost() {
  const view = useAppStore((s) => s.view);
  return (
    <ViewErrorBoundary key={view}>
      <Suspense fallback={<ViewLoading />}>
        {view === 'builder' && <BuilderView />}
        {view === 'workshop' && <WorkshopView />}
        {view === 'platelab' && <PlateLabView />}
        {view === 'results' && <ResultsView />}
      </Suspense>
    </ViewErrorBoundary>
  );
}
