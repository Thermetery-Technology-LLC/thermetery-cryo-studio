/**
 * Small inline SVG icons for each part kind. Stroke-based, colored via
 * currentColor so CSS themes them (accent for cold, --hot for hot sides).
 */
import type { PartKind } from '../../store/graphTypes';

export function PartIcon({ kind, size = 18 }: { kind: PartKind; size?: number }) {
  const common = {
    width: size,
    height: size,
    viewBox: '0 0 24 24',
    fill: 'none',
    stroke: 'currentColor',
    strokeWidth: 1.7,
    strokeLinecap: 'round' as const,
    strokeLinejoin: 'round' as const,
    'aria-hidden': true,
  };
  switch (kind) {
    case 'compressor':
      return (
        <svg {...common}>
          <circle cx="12" cy="12" r="8.5" />
          <path d="M8.5 15.5 12 7.5l3.5 8" />
        </svg>
      );
    case 'condenser':
      return (
        <svg {...common}>
          <rect x="3" y="10" width="18" height="8.5" rx="1.5" />
          <path d="M7.5 10v8.5M12 10v8.5M16.5 10v8.5" opacity="0.55" />
          <path d="M7 6.5V3.5M12 6.5V3.5M17 6.5V3.5" />
        </svg>
      );
    case 'evaporator':
      return (
        <svg {...common}>
          <rect x="3" y="4" width="18" height="8.5" rx="1.5" />
          <path d="M7.5 4v8.5M12 4v8.5M16.5 4v8.5" opacity="0.55" />
          <path d="M12 15.5v5M9.8 16.6l4.4 2.8M14.2 16.6l-4.4 2.8" />
        </svg>
      );
    case 'coldplate':
      return (
        <svg {...common}>
          <rect x="3" y="12.5" width="18" height="5" rx="1" />
          <rect x="8" y="6" width="8" height="6.5" rx="1" />
          <path d="M6 17.5v3M10 17.5v3M14 17.5v3M18 17.5v3" opacity="0.7" />
        </svg>
      );
    case 'txv':
      return (
        <svg {...common}>
          <path d="M4.5 8.5v7.5l7.5-3.75L4.5 8.5Z" />
          <path d="M19.5 8.5v7.5L12 12.25l7.5-3.75Z" />
          <path d="M12 12V6.5M9 6.5h6" />
        </svg>
      );
    case 'captube':
      return (
        <svg {...common}>
          <path d="M2 12h2.6" />
          <circle cx="8" cy="12" r="3.1" />
          <circle cx="13" cy="12" r="3.1" />
          <circle cx="18" cy="12" r="3.1" />
          <path d="M21.1 12H22" />
        </svg>
      );
    case 'cascadehx':
      return (
        <svg {...common}>
          <rect x="3" y="5.5" width="18" height="13" rx="2" />
          <path d="M6.5 10h9.5m0 0-2.2-2.2M16 10l-2.2 2.2" />
          <path d="M17.5 14.5H8m0 0 2.2-2.2M8 14.5l2.2 2.2" opacity="0.8" />
        </svg>
      );
  }
}
