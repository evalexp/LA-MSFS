// Inline SVG icons. Stroke-based, 24x24 grid, no external icon font.

interface IconProps {
  size?: number;
  class?: string;
}

function svgProps(size: number) {
  return {
    width: size,
    height: size,
    viewBox: '0 0 24 24',
    fill: 'none',
    stroke: 'currentColor',
    'stroke-width': 1.8,
    'stroke-linecap': 'round' as const,
    'stroke-linejoin': 'round' as const,
    'aria-hidden': true,
  };
}

export function PlaneIcon({ size = 16, class: cls }: IconProps) {
  return (
    <svg {...svgProps(size)} class={cls}>
      <path d="M12 3.5c.9 0 1.6 1 1.6 2.3v3.9l5.9 3.3v1.7l-5.9-1.7v4.2l1.9 1.4v1.4L12 19.2l-3.5.8v-1.4l1.9-1.4V13L4.5 14.7v-1.7l5.9-3.3V5.8c0-1.3.7-2.3 1.6-2.3Z" />
    </svg>
  );
}

export function HistoryIcon({ size = 16, class: cls }: IconProps) {
  return (
    <svg {...svgProps(size)} class={cls}>
      <path d="M4 12a8 8 0 1 0 2.4-5.7" />
      <path d="M4 5v3.5h3.5" />
      <path d="M12 8v4.4l2.8 1.7" />
    </svg>
  );
}

export function SettingsIcon({ size = 16, class: cls }: IconProps) {
  return (
    <svg {...svgProps(size)} class={cls}>
      <path d="M4 7h6M14 7h6M4 17h10M18 17h2" />
      <circle cx="12" cy="7" r="2.1" />
      <circle cx="16" cy="17" r="2.1" />
    </svg>
  );
}

export function LocationIcon({ size = 16, class: cls }: IconProps) {
  return (
    <svg {...svgProps(size)} class={cls}>
      <path d="M12 21s6-5.2 6-10.2A6 6 0 0 0 6 10.8C6 15.8 12 21 12 21Z" />
      <circle cx="12" cy="10.6" r="2.2" />
    </svg>
  );
}

export function BounceIcon({ size = 14, class: cls }: IconProps) {
  return (
    <svg {...svgProps(size)} class={cls}>
      <path d="M3 17h4c2.2 0 2.8-7 5-7s2.8 3 4.2 3H21" />
      <path d="M5 20h14" opacity=".45" />
    </svg>
  );
}

export function AlertIcon({ size = 16, class: cls }: IconProps) {
  return (
    <svg {...svgProps(size)} class={cls}>
      <path d="M12 4 3.5 19h17L12 4Z" />
      <path d="M12 10v4.2" />
      <circle cx="12" cy="16.6" r=".6" fill="currentColor" stroke="none" />
    </svg>
  );
}

export function CloseIcon({ size = 14, class: cls }: IconProps) {
  return (
    <svg {...svgProps(size)} class={cls}>
      <path d="m6 6 12 12M18 6 6 18" />
    </svg>
  );
}

export function CheckIcon({ size = 14, class: cls }: IconProps) {
  return (
    <svg {...svgProps(size)} class={cls}>
      <path d="m5 12.5 4.2 4.2L19 7" />
    </svg>
  );
}

export function DownloadIcon({ size = 15, class: cls }: IconProps) {
  return (
    <svg {...svgProps(size)} class={cls}>
      <path d="M12 4v10.5M8 11l4 4 4-4M5 19.5h14" />
    </svg>
  );
}
