import type { RatingView } from '../shared/viewModel';

export function RatingChip({
  rating,
  size = 'md',
}: {
  rating: RatingView;
  size?: 'sm' | 'md' | 'lg';
}) {
  return (
    <span class={`rating-chip tone-${rating.tone} size-${size}`}>
      <span class="rating-dot" aria-hidden="true" />
      <span>{rating.label}</span>
    </span>
  );
}
