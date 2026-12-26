import { t, type Locale } from '../shared/i18n';
import type { ApproachView, ResultView } from '../shared/viewModel';
import { BounceIcon } from './icons';
import { RatingChip } from './RatingChip';
import { RunwayDiagram } from './RunwayDiagram';

export function LandingView({
  view,
  locale,
  canBackToLatest = false,
  onViewHistory,
  onBackToLatest,
  embedded = false,
}: {
  view: ResultView | ApproachView;
  locale: Locale;
  canBackToLatest?: boolean;
  onViewHistory?: () => void;
  onBackToLatest?: () => void;
  embedded?: boolean;
}) {
  const approach = view.stage === 'approach';
  const hasPlace = !approach && Boolean(view.airportIdent || view.airportName || view.runwayLabel);
  const pendingRunway = view.stage === 'provisional' && !view.runway;
  return (
    <div class={`result result-${view.stage}${embedded ? ' result-embedded' : ''}`}>
      {approach ? (
        <div class="context flight-context">
          <div class="context-row">
            <span class="flight-direction">HDG <strong>{view.heading}</strong></span>
            <span class="flight-direction">TRK <strong>{view.track}</strong></span>
          </div>
          <div class="context-meta">{t(locale, 'approach.trackReference')}</div>
        </div>
      ) : !embedded ? (
      <div class="context">
        <div class="context-row">
          <div class="context-place">
            {view.airportIdent ? <span class="airport-ident">{view.airportIdent}</span> : null}
            {view.airportName ? <span class="airport-name">{view.airportName}</span> : null}
            {view.runwayLabel ? (
              <span class="rwy-chip">{view.runwayLabel}</span>
            ) : (
              <span class="rwy-chip muted">{t(locale, pendingRunway ? 'landing.matching' : 'landing.noRunway')}</span>
            )}
            {!hasPlace && !pendingRunway ? (
              <span class="airport-missing">{t(locale, 'landing.unknownAirport')}</span>
            ) : null}
          </div>
        </div>
        <div class="context-meta">
          <span class="aircraft">{view.aircraft}</span>
          <span class="time">{view.time}</span>
        </div>
      </div>
      ) : null}

      <div class="hero">
        <div class="hero-stat hero-rate">
          <div class="hero-number">
            <span class="hero-value">{view.rateValue}</span>
            <span class="hero-unit">{view.rateUnit}</span>
          </div>
          <div class="hero-label">{t(locale, approach ? 'approach.rate' : 'landing.rate')}</div>
        </div>
        <div class="hero-stat hero-g">
          <div class="hero-number">
            <span class="hero-value">{view.gValue}</span>
            <span class="hero-unit">G</span>
          </div>
          <div class="hero-label">{t(locale, approach ? 'approach.currentG' : 'landing.peakG')}</div>
        </div>
        {approach ? (
          <div class="hero-stat hero-altitude">
            <div class="hero-number">
              <span class="hero-value">{view.agl}</span>
              <span class="hero-unit">{view.altitudeUnit}</span>
            </div>
            <div class="hero-label">{t(locale, 'approach.agl')}</div>
          </div>
        ) : (
          <div class="hero-rating">
            <RatingChip rating={view.rating} size="lg" />
          </div>
        )}
      </div>

      {!approach && view.bounceHeadline ? (
        <div class="bounce-banner">
          <BounceIcon size={14} />
          <span>{view.bounceHeadline}</span>
        </div>
      ) : null}

      <div class="main-grid">
        <div class="runway-col">
          {approach ? (
            <div class="wind-dial">
              <svg viewBox="0 0 120 120" aria-hidden="true">
                <circle cx="60" cy="60" r="52" fill="none" stroke="#424e5c" />
                <path d="M60 8v10 M60 102v10 M8 60h10 M102 60h10 M23 23l5 5 M97 23l-5 5 M23 97l5-5 M97 97l-5-5" stroke="#72808e" stroke-width="2" />
                <path d="M60 21v78" stroke="#72808e" stroke-dasharray="3 4" />
                {view.crab !== null ? (
                  <path transform={`rotate(${view.crab} 60 60)`} fill="#2aa9ff"
                    d="M60 39Q63 40 63 46V55L80 64V68L63 63V74L69 78V81L60 79L51 81V78L57 74V63L40 68V64L57 55V46Q57 40 60 39Z" />
                ) : null}
                {view.windAngle !== null ? (
                  <path transform={`rotate(${view.windAngle} 60 60)`} d="M60 4v28 M52 24l8 8 8-8"
                    fill="none" stroke="#f5b942" stroke-width="3" stroke-linecap="round" stroke-linejoin="round" />
                ) : null}
              </svg>
              <span>{t(locale, 'approach.windTrack')}</span>
            </div>
          ) : pendingRunway ? (
            <div class="runway-empty"><div class="runway-coords">{view.coordinates}</div></div>
          ) : (
            <RunwayDiagram runway={view.runway} coordinates={view.coordinates} locale={locale} />
          )}
        </div>
        <div class="metrics" role="list">
          {view.metrics.map((metric) => (
            <div class="metric-row" role="listitem" key={metric.key} data-metric={metric.key}>
              <span class="metric-label">{metric.label}</span>
              <span class="metric-value">
                {metric.value}
                {metric.sub ? <span class="metric-sub">{metric.sub}</span> : null}
              </span>
            </div>
          ))}
        </div>
      </div>

      {!approach && view.bounces.length > 0 ? (
        <section class="bounces">
          <h3 class="section-title">{t(locale, 'landing.bounceTitle')}</h3>
          {view.bounces.map((bounce) => (
            <div class="bounce-row" key={bounce.key}>
              <div class="bounce-main">
                <span class="bounce-title">{bounce.title}</span>
                <span class="bounce-values">
                  <span class="bounce-rate">{bounce.rate}</span>
                  <span class="bounce-g">{bounce.g}</span>
                </span>
              </div>
              {bounce.centerline ? <div class="bounce-sub">{bounce.centerline}</div> : null}
            </div>
          ))}
        </section>
      ) : null}

      {!approach && !embedded ? (
        <div class="result-footer">
          <span class="save-state">
            <span class={`save-dot stage-${view.stage}`} aria-hidden="true" />
            <span>{view.statusLine}</span>
          </span>
          <span class="footer-actions">
            {canBackToLatest ? (
              <button type="button" class="link-btn" onClick={onBackToLatest}>
                {t(locale, 'landing.backToLatest')}
              </button>
            ) : null}
            {onViewHistory ? (
              <button type="button" class="link-btn accent" onClick={onViewHistory}>
                {t(locale, 'landing.viewHistory')}
              </button>
            ) : null}
          </span>
        </div>
      ) : null}
    </div>
  );
}
