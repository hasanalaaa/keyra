// Keyra could not open its vault at start-up (SPEC §5): try again first, and only the owner,
// with the button, erases it. The app keeps asking, so a Keyra that recovers opens by itself.
import { useState } from 'preact/hooks';
import { Contour } from '../components/Icon';
import { Button } from '../components/ui';
import { lazy } from '../components/Lazy';
import { t } from '../lib/i18n';
import { LangButton } from './common';

const EraseFlow = lazy(() => import('./Device').then((m) => m.EraseFlow));

export function StorageProblem() {
  const [erase, setErase] = useState(false);
  return (
    <main class="page hero-page paper">
      <div class="top-actions">
        <LangButton />
      </div>
      <div class="hero-col">
        <div class="hero-card unlock">
          <Contour size={72} class="locked-glyph" />
          <h1 class="display">{t('storageTitle')}</h1>
          <p class="subtitle" role="alert">
            {t('storageRetry')}
          </p>
          <p class="callout">{t('storageErase')}</p>
          <Button variant="ghost" onClick={() => setErase(true)}>
            {t('eraseRow')}
          </Button>
        </div>
      </div>
      {erase && <EraseFlow onClose={() => setErase(false)} />}
    </main>
  );
}
