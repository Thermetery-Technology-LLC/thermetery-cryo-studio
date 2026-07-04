/**
 * State-point table for one loop. Units live in the header row; cells are
 * bare numbers (monospace). fmt() renders any non-finite value as '—'.
 */
import type { StatePoint } from '../../engine/types';
import { fmt, toBar, toC, toKJkg } from '../units';

export default function StatePointTable({ points }: { points: StatePoint[] }) {
  return (
    <div className="rv-table-wrap">
      <table className="rv-table">
        <thead>
          <tr>
            <th className="rv-th-left">Pt</th>
            <th className="rv-th-left">Label</th>
            <th>P (bar)</th>
            <th>T (°C)</th>
            <th>h (kJ/kg)</th>
            <th>s (kJ/kg·K)</th>
            <th>ρ (kg/m³)</th>
            <th>x (—)</th>
          </tr>
        </thead>
        <tbody>
          {points.map((p) => (
            <tr key={p.id}>
              <td className="num rv-td-left">{p.id}</td>
              <td className="rv-td-label">{p.label}</td>
              <td className="num">{fmt(toBar(p.P), 2)}</td>
              <td className="num">{fmt(toC(p.T), 1)}</td>
              <td className="num">{fmt(toKJkg(p.h), 1)}</td>
              <td className="num">{fmt(toKJkg(p.s), 3)}</td>
              <td className="num">{fmt(p.rho, 1)}</td>
              <td className="num">{p.quality === null ? '—' : fmt(p.quality, 3)}</td>
            </tr>
          ))}
          {points.length === 0 && (
            <tr>
              <td colSpan={8} className="rv-td-empty">
                No state points reported
              </td>
            </tr>
          )}
        </tbody>
      </table>
    </div>
  );
}
