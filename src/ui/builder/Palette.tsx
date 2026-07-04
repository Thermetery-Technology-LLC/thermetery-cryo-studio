/**
 * Part palette — one card per part kind. Clicking adds the part near the
 * center of the current viewport via store.addPart.
 */
import type { RefObject } from 'react';
import { useReactFlow } from '@xyflow/react';
import { useAppStore } from '../../store/appStore';
import { PART_LABELS, type PartKind } from '../../store/graphTypes';
import { PartIcon } from './icons';

const ORDER: PartKind[] = [
  'compressor',
  'condenser',
  'evaporator',
  'coldplate',
  'txv',
  'captube',
  'cascadehx',
];

const DESCRIPTIONS: Record<PartKind, string> = {
  compressor: 'Sets refrigerant + mass flow; one per loop',
  condenser: 'Rejects heat to air or water (ε-NTU)',
  evaporator: 'Cools a medium stream (chiller / air coil)',
  coldplate: 'Imposed electronics load in watts',
  txv: 'Expansion valve holding fixed superheat',
  captube: 'Capillary tube — superheat floats',
  cascadehx: 'Couples the low and high stages of a cascade',
};

export function Palette({ canvasRef }: { canvasRef: RefObject<HTMLDivElement | null> }) {
  const addPart = useAppStore((s) => s.addPart);
  const { screenToFlowPosition } = useReactFlow();

  const add = (kind: PartKind) => {
    const rect = canvasRef.current?.getBoundingClientRect();
    const cx = rect ? rect.left + rect.width / 2 : window.innerWidth / 2;
    const cy = rect ? rect.top + rect.height / 2 : window.innerHeight / 2;
    // small deterministic scatter so stacked parts stay visible
    const n = useAppStore.getState().nodes.length;
    const pos = screenToFlowPosition({
      x: cx + ((n % 3) - 1) * 48,
      y: cy + ((Math.floor(n / 3) % 3) - 1) * 40,
    });
    addPart(kind, pos);
  };

  return (
    <aside className="builder-palette">
      <h3 className="palette-title">Parts</h3>
      {ORDER.map((kind) => (
        <button
          key={kind}
          type="button"
          className="palette-card"
          onClick={() => add(kind)}
          title={`Add ${PART_LABELS[kind]}`}
        >
          <span className={`palette-card__icon palette-card__icon--${kind}`}>
            <PartIcon kind={kind} size={20} />
          </span>
          <span className="palette-card__text">
            <span className="palette-card__name">{PART_LABELS[kind]}</span>
            <span className="palette-card__desc">{DESCRIPTIONS[kind]}</span>
          </span>
        </button>
      ))}
      <p className="palette-hint">
        Wire parts left → right following the refrigerant flow, back into the compressor suction.
      </p>
    </aside>
  );
}
