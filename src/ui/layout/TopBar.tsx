/**
 * App chrome: brand, view tabs, Run, Save/Load design, demo loader.
 */
import { useEffect, useRef, useState } from 'react';
import { useAppStore, type AppView } from '../../store/appStore';
import { demos } from '../../store/demos';
import './layout.css';

const TABS: { id: AppView; label: string }[] = [
  { id: 'builder', label: 'Builder' },
  { id: 'workshop', label: 'Workshop' },
  { id: 'platelab', label: 'Plate Lab' },
  { id: 'results', label: 'Results' },
];

function SnowflakeIcon() {
  return (
    <svg
      className="brand-icon"
      viewBox="0 0 24 24"
      width="18"
      height="18"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.7"
      strokeLinecap="round"
      aria-hidden="true"
    >
      <path d="M12 2v20M3.3 7l17.4 10M3.3 17L20.7 7" />
      <path d="M12 2l-2.2 2.6M12 2l2.2 2.6M12 22l-2.2-2.6M12 22l2.2-2.6" />
      <path d="M3.3 7l3.4.3M3.3 7l.3-3.4M20.7 17l-3.4-.3M20.7 17l-.3 3.4" />
      <path d="M3.3 17l.3 3.4M3.3 17l3.4-.3M20.7 7l-.3-3.4M20.7 7l-3.4.3" />
    </svg>
  );
}

function saveDesignFile(json: string) {
  const stamp = new Date().toISOString().slice(0, 10);
  const blob = new Blob([json], { type: 'application/json' });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = `cryo-studio-${stamp}.cryostudio.json`;
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

export default function TopBar() {
  const view = useAppStore((s) => s.view);
  const setView = useAppStore((s) => s.setView);
  const runCycle = useAppStore((s) => s.runCycle);
  const cycleRunning = useAppStore((s) => s.cycleRunning);
  const workerStatus = useAppStore((s) => s.workerStatus);

  const fileRef = useRef<HTMLInputElement>(null);
  const demoWrapRef = useRef<HTMLDivElement>(null);
  const [demosOpen, setDemosOpen] = useState(false);
  const [loadError, setLoadError] = useState<string | null>(null);

  // dismiss the demo menu on outside click / Escape
  useEffect(() => {
    if (!demosOpen) return;
    const onPointerDown = (ev: PointerEvent) => {
      if (demoWrapRef.current && !demoWrapRef.current.contains(ev.target as Node)) {
        setDemosOpen(false);
      }
    };
    const onKeyDown = (ev: KeyboardEvent) => {
      if (ev.key === 'Escape') setDemosOpen(false);
    };
    window.addEventListener('pointerdown', onPointerDown);
    window.addEventListener('keydown', onKeyDown);
    return () => {
      window.removeEventListener('pointerdown', onPointerDown);
      window.removeEventListener('keydown', onKeyDown);
    };
  }, [demosOpen]);

  // auto-dismiss load errors
  useEffect(() => {
    if (loadError === null) return;
    const t = setTimeout(() => setLoadError(null), 6000);
    return () => clearTimeout(t);
  }, [loadError]);

  const handleSave = () => {
    saveDesignFile(useAppStore.getState().serializeDesign());
  };

  const handleFileChosen = async (file: File | null) => {
    if (!file) return;
    try {
      const json = await file.text();
      const res = useAppStore.getState().loadDesign(json);
      if (!res.ok) {
        setLoadError(res.error ?? 'Could not load design');
      } else {
        setLoadError(null);
        useAppStore.getState().setView('builder');
      }
    } catch (err) {
      setLoadError(err instanceof Error ? err.message : String(err));
    }
  };

  const loadDemo = (demoId: string) => {
    const demo = demos.find((d) => d.id === demoId);
    if (!demo) return;
    // deep-clone so reloading a demo never aliases the canonical objects
    useAppStore.getState().setGraph(structuredClone(demo.nodes), structuredClone(demo.edges));
    useAppStore.getState().setView('builder');
    setDemosOpen(false);
  };

  const runDisabled = workerStatus !== 'ready' || cycleRunning;

  return (
    <header className="topbar">
      <div className="brand">
        <SnowflakeIcon />
        <span className="brand-name">
          <span className="brand-cryo">Cryo</span>Studio
        </span>
        <span className="brand-tag">design it cold, before you braze it</span>
      </div>

      <nav className="tabs" aria-label="Views">
        {TABS.map((t) => (
          <button
            key={t.id}
            type="button"
            className={`tab${view === t.id ? ' active' : ''}`}
            aria-current={view === t.id ? 'page' : undefined}
            onClick={() => setView(t.id)}
          >
            {t.label}
          </button>
        ))}
      </nav>

      <div className="topbar-actions">
        {loadError !== null && (
          <span className="load-error" role="alert" title={loadError}>
            load failed: {loadError}
          </span>
        )}

        <div className="demo-wrap" ref={demoWrapRef}>
          <button
            type="button"
            className="btn"
            aria-haspopup="menu"
            aria-expanded={demosOpen}
            onClick={() => setDemosOpen((v) => !v)}
          >
            Demos
            <span className="caret" aria-hidden="true">
              ▾
            </span>
          </button>
          {demosOpen && (
            <div className="demo-menu" role="menu">
              {demos.map((d) => (
                <button
                  key={d.id}
                  type="button"
                  className="demo-item"
                  role="menuitem"
                  onClick={() => loadDemo(d.id)}
                >
                  <span className="demo-item-name">{d.name}</span>
                  <span className="demo-item-desc">{d.description}</span>
                </button>
              ))}
            </div>
          )}
        </div>

        <button type="button" className="btn" onClick={handleSave} title="Download the current design as a .cryostudio.json file">
          Save
        </button>
        <button
          type="button"
          className="btn"
          onClick={() => fileRef.current?.click()}
          title="Load a .cryostudio.json design file"
        >
          Load
        </button>
        <input
          ref={fileRef}
          type="file"
          accept=".json,application/json"
          className="file-input-hidden"
          onChange={(e) => {
            void handleFileChosen(e.target.files?.[0] ?? null);
            e.target.value = ''; // allow re-selecting the same file
          }}
        />

        <button
          type="button"
          className="btn btn-primary btn-run"
          disabled={runDisabled}
          onClick={() => void runCycle()}
          title={
            workerStatus !== 'ready'
              ? 'Engine is not ready'
              : 'Compile the graph and solve the cycle'
          }
        >
          {cycleRunning ? <span className="spinner" aria-hidden="true" /> : <span aria-hidden="true">▶</span>}
          {cycleRunning ? 'Solving' : 'Run'}
        </button>
      </div>
    </header>
  );
}
