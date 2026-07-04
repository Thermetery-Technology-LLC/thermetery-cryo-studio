import { useEffect } from 'react';
import { useAppStore } from './store/appStore';
import TopBar from './ui/layout/TopBar';
import StatusBar from './ui/layout/StatusBar';
import ViewHost from './ui/layout/ViewHost';
import './ui/layout/layout.css';

export default function App() {
  const initEngine = useAppStore((s) => s.initEngine);

  // boot the engine worker once; getEngine().ready() is memoized, so the
  // StrictMode double-invoke is harmless
  useEffect(() => {
    void initEngine();
  }, [initEngine]);

  return (
    <div className="app-shell">
      <TopBar />
      <main className="app-view">
        <ViewHost />
      </main>
      <StatusBar />
    </div>
  );
}
