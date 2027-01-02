// One place that turns API failures into user-facing copy (SPEC §5 error codes).
import { ApiError } from './api';
import { t, type Key } from './i18n';

export function errorText(e: unknown, fallback: Key = 'genericError'): string {
  if (e instanceof ApiError) {
    if (e.code === 'busy') return t(e.status === 409 ? 'busyOther' : 'busyNow');
    if (e.code === 'full') return t('full');
    if (e.code === 'too_large') return t('tooLarge');
    if (e.code === 'ble_disabled') return t('bleOffError');
    if (e.code === 'bonds_full') return t('bondsFull');
    if (e.code === 'ble_unavailable') return t('bleUnavailable');
    if (e.code === 'entry_changed') return t('revealChanged');
    if (e.code === 'session_required') return t('eraseSessionRequired');
    if (e.code === 'corrupt') return t('besideDamage');
  }
  return t(fallback);
}

/** SPEC §17, §18: a tokens or tags record this firmware cannot read (it is never written over). */
export const recordError = (e: unknown): Key | null =>
  e instanceof ApiError ? (e.code === 'unsupported_format' ? 'recordNewer' : e.code === 'corrupt' ? 'recordCorrupt' : null) : null;

/** errorText for the token and tag screens: an unreadable record says why. */
export const recordErrorText = (e: unknown): string => {
  const k = recordError(e);
  return k ? t(k) : errorText(e);
};

/** 401s are handled globally (the app shows Unlock), so callers should not toast them. */
export const isLockedError = (e: unknown): boolean => e instanceof ApiError && e.status === 401 && e.code === 'locked';
