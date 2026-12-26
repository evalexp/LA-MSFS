import { t, type Locale } from '../shared/i18n';
import { clamp } from '../shared/units';
import type { RunwayView } from '../shared/viewModel';
import { LocationIcon } from './icons';

export function RunwayDiagram({
  runway,
  coordinates,
  locale,
}: {
  runway: RunwayView | null;
  coordinates: string | null;
  locale: Locale;
}) {
  if (!runway) {
    return (
      <div class="runway-empty">
        <div class="runway-empty-icon">
          <LocationIcon size={22} />
        </div>
        <div class="runway-empty-title">{t(locale, 'landing.noRunway')}</div>
        {coordinates ? <div class="runway-coords">{coordinates}</div> : null}
        <div class="runway-empty-hint">{t(locale, 'landing.noRunwayHint')}</div>
      </div>
    );
  }

  const widthRatio = runway.widthFt > 0 ? runway.centerlineOffsetFt / (runway.widthFt / 2) : 0;
  const markerX = 70 + clamp(widthRatio, -1.25, 1.25) * 36;
  const markerY = 16 + clamp(runway.percentAlong, -0.03, 1.04) * 196;

  const thresholdBars = [];
  const barW = 4.4;
  const gap = 4.2;
  const totalW = 8 * barW + 7 * gap;
  const barStart = 34 + (72 - totalW) / 2;
  for (let i = 0; i < 8; i += 1) {
    thresholdBars.push(
      <rect
        key={`th-${i}`}
        x={barStart + i * (barW + gap)}
        y={19}
        width={barW}
        height={6.5}
        rx={0.3}
        fill="rgba(255,255,255,0.78)"
      />,
    );
  }

  const tdzBlocks = [];
  for (const y of [48, 74]) {
    tdzBlocks.push(
      <rect key={`tdz-l-${y}`} x={51.5} y={y} width={4.2} height={12} rx={0.4} fill="rgba(255,255,255,0.42)" />,
      <rect key={`tdz-r-${y}`} x={84.3} y={y} width={4.2} height={12} rx={0.4} fill="rgba(255,255,255,0.42)" />,
    );
  }

  const dotLeft = `${50 + runway.gauge.position * 46}%`;

  return (
    <div class="runway-figure">
      <div class="runway-canvas">
        <svg viewBox="0 0 140 240" role="img" aria-label={`Runway ${runway.designator}`}>
          <rect
            x="34"
            y="16"
            width="72"
            height="196"
            rx="1.8"
            fill="#2a313a"
            stroke="rgba(255,255,255,0.22)"
            stroke-width="1"
          />
          <rect x="34" y="16" width="72" height="7" fill="rgba(255,255,255,0.045)" />
          <rect x="34" y="205" width="72" height="7" fill="rgba(255,255,255,0.045)" />
          {thresholdBars}
          <line
            x1="70"
            y1="39"
            x2="70"
            y2="201"
            stroke="rgba(255,255,255,0.58)"
            stroke-width="1.15"
            stroke-dasharray="7 6"
          />
          {tdzBlocks}
          <rect x="49.5" y="107" width="6" height="17" rx="0.5" fill="rgba(255,255,255,0.82)" />
          <rect x="84.5" y="107" width="6" height="17" rx="0.5" fill="rgba(255,255,255,0.82)" />
          <g transform={`translate(${markerX.toFixed(1)} ${markerY.toFixed(1)}) scale(0.86)`}>
            <path
              d="M0 -11.5 L2.7 -3.2 L10.5 0.8 L10.5 4 L2.7 2.1 L2.3 8.2 L6.2 10.7 L6.2 12.9 L0 11.2 L-6.2 12.9 L-6.2 10.7 L-2.3 8.2 L-2.7 2.1 L-10.5 4 L-10.5 0.8 L-2.7 -3.2 Z"
              fill="#2aa9ff"
              stroke="#0c141c"
              stroke-width="1.25"
              stroke-linejoin="round"
            />
          </g>
        </svg>
      </div>

      <div class="cl-gauge">
        <div class="cl-gauge-track" aria-hidden="true">
          <span class="cl-gauge-mid" />
          <span
            class={`cl-gauge-dot side-${runway.gauge.side}${runway.gauge.clamped ? ' is-clamped' : ''}`}
            style={{ left: dotLeft }}
            title={runway.gauge.text}
          />
        </div>
        <div class="cl-gauge-foot">
          <span class="cl-gauge-value">{runway.gauge.text}</span>
          <span class="cl-gauge-range">{runway.gauge.label}</span>
        </div>
      </div>

      <div class="runway-caption">{runway.caption}</div>
    </div>
  );
}
