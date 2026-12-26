import { useState } from 'preact/hooks';
import { t, type Locale } from '../shared/i18n';
import type { HistoryRowView, ResultView } from '../shared/viewModel';
import { AlertIcon, PlaneIcon } from './icons';
import { LandingView } from './LandingView';
import { RatingChip } from './RatingChip';

export function EmptyState({ locale, compact = false, disabled = false }: { locale: Locale; compact?: boolean; disabled?: boolean }) {
  return (
    <div class={`empty-state${compact ? ' compact' : ''}`}>
      <div class="empty-icon">
        <PlaneIcon size={22} />
      </div>
      <div class="empty-title">{t(locale, disabled ? 'status.disabled' : 'landing.emptyTitle')}</div>
      <div class="empty-hint">{t(locale, compact ? 'history.emptyHint' : disabled ? 'landing.disabledHint' : 'landing.emptyHint')}</div>
    </div>
  );
}

export function HistoryView({
  locale,
  rows,
  summary,
  loading,
  loadingMore,
  error,
  loadedCount,
  total,
  expandedId,
  expandedLoading,
  expandedView,
  onToggle,
  onDelete,
  deleteDisabled,
  onLoadMore,
  onRetry,
}: {
  locale: Locale;
  rows: HistoryRowView[];
  summary: string | null;
  loading: boolean;
  loadingMore: boolean;
  error: boolean;
  loadedCount: number;
  total: number;
  expandedId: string | null;
  expandedLoading: boolean;
  expandedView: ResultView | null;
  onToggle: (id: string) => void;
  onDelete: (id: string) => void;
  deleteDisabled: boolean;
  onLoadMore: () => void;
  onRetry: () => void;
}) {
  const [confirmId, setConfirmId] = useState<string | null>(null);
  if (loading && rows.length === 0) {
    return (
      <div class="pane-state">
        <span>{t(locale, 'history.loading')}</span>
      </div>
    );
  }

  if (error && rows.length === 0) {
    return (
      <div class="pane-state error-state">
        <div class="empty-icon warn">
          <AlertIcon size={20} />
        </div>
        <div class="empty-title">{t(locale, 'history.loadError')}</div>
        <button type="button" class="btn btn-secondary" onClick={onRetry}>
          {t(locale, 'history.retry')}
        </button>
      </div>
    );
  }

  if (rows.length === 0) {
    return <EmptyState locale={locale} compact />;
  }

  const hasMore = loadedCount < total;

  return (
    <div class="history-pane">
      {summary ? <div class="history-summary">{summary}</div> : null}

      <div class="history-list">
        {rows.map((row) => {
          const expanded = expandedId === row.id;
          return (
            <div key={row.id} class={`history-item${expanded ? ' is-expanded' : ''}`}>
              <button
                type="button"
                class={`history-row${expanded ? ' is-pending' : ''}`}
                aria-expanded={expanded}
                onClick={() => { setConfirmId(null); onToggle(row.id); }}
              >
                <div class="history-top">
                  <span class="history-when">{row.when}</span>
                  <span class="history-place">{row.place}</span>
                  <RatingChip rating={row.rating} size="sm" />
                  <span class={`history-chevron${expanded ? ' is-open' : ''}`} aria-hidden="true">
                    <svg width="12" height="12" viewBox="0 0 12 12" focusable="false">
                      <path
                        d="M2.5 4.5 L6 8 L9.5 4.5"
                        fill="none"
                        stroke="currentColor"
                        stroke-width="1.6"
                        stroke-linecap="round"
                        stroke-linejoin="round"
                      />
                    </svg>
                  </span>
                </div>
                <div class="history-bottom">
                  <span class="history-aircraft">{row.aircraft}</span>
                  <span class="history-figures">
                    <span class="history-rate">{row.rate}</span>
                    <span class="history-g">{row.g}</span>
                    <span class="history-bounces">{row.bounces}</span>
                  </span>
                </div>
              </button>
              {expanded ? (
                <div class="history-expanded">
                  <div class="history-delete">
                    {confirmId === row.id ? (
                      <>
                        <span>{t(locale, 'history.confirmDelete')}</span>
                        <button type="button" class="btn btn-secondary" onClick={() => setConfirmId(null)}>
                          {t(locale, 'settings.clearNo')}
                        </button>
                        <button type="button" class="btn btn-danger" disabled={deleteDisabled}
                          onClick={() => { setConfirmId(null); onDelete(row.id); }}>
                          {t(locale, 'history.delete')}
                        </button>
                      </>
                    ) : (
                      <button type="button" class="btn btn-danger-ghost" disabled={deleteDisabled}
                        onClick={() => setConfirmId(row.id)}>
                        {t(locale, 'history.deleteRecord')}
                      </button>
                    )}
                  </div>
                  {expandedView ? (
                    <LandingView view={expandedView} locale={locale} embedded />
                  ) : (
                    <div class="history-detail-loading">
                      {expandedLoading ? t(locale, 'history.loading') : t(locale, 'history.loadError')}
                    </div>
                  )}
                </div>
              ) : null}
            </div>
          );
        })}
      </div>

      {error && rows.length > 0 ? (
        <div class="history-error-inline">
          <span>{t(locale, 'history.loadError')}</span>
          <button type="button" class="link-btn accent" onClick={onRetry}>
            {t(locale, 'history.retry')}
          </button>
        </div>
      ) : null}

      {hasMore ? (
        <button
          type="button"
          class="btn btn-secondary btn-block"
          disabled={loadingMore}
          onClick={onLoadMore}
        >
          {loadingMore ? t(locale, 'history.loading') : t(locale, 'history.loadMore')}
        </button>
      ) : null}
    </div>
  );
}
