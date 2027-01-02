// Backup and restore (DESIGN §5.8): two screens, #/backup and #/restore, both under Device.
import { useEffect, useState } from 'preact/hooks';
import { Button, Notice, SecretField, Segmented, StrengthMeter } from '../components/ui';
import { Alert, Sheet } from '../components/Sheet';
import { Ready } from '../components/Ready';
import { ApiError, api } from '../lib/api';
import { usePresence, usePressGate } from '../lib/actions';
import { errorText, isLockedError } from '../lib/errors';
import { accountCount, passkeyCount, t } from '../lib/i18n';
import { back } from '../lib/router';
import { getState, loadEntries, setState, toast } from '../lib/store';
import { sameExport } from '../lib/sameExport';
import { minHint } from './common';

export function BackupSheet({ part }: { part: 'backup' | 'restore' }) {
  return (
    <Sheet title={part === 'backup' ? t('backupHead') : t('restoreHead')} size="md" onClose={() => back('/device')}>
      <div class="backup">{part === 'backup' ? <BackupPart /> : <RestorePart />}</div>
    </Sheet>
  );
}

function BackupPart() {
  const [pass, setPass] = useState('');
  const [busy, setBusy] = useState(false);
  // settings.passkeysInBackup decides whether the file holds passkeys; null until known,
  // so the text never claims the wrong thing.
  const [passkeys, setPasskeys] = useState<boolean | null>(null);
  const [latest, setLatest] = useState<Blob | null>(null);
  const [result, setResult] = useState<'backupMatch' | 'backupMismatch' | 'backupChecking' | null>(null);
  // Keyra refused before any press: damaged data would be missing, or the file too big to restore.
  const [refused, setRefused] = useState<'corrupt' | 'full' | null>(null);
  const compare = async (file: File) => {
    if (!latest) return;
    setResult('backupChecking');
    const same = await sameExport(latest, file).catch(() => false);
    setResult(same ? 'backupMatch' : 'backupMismatch');
  };
  // Unknown passkeys only hide the text below: a failed settings request must not block a backup.
  const ok = result !== 'backupChecking' && Array.from(pass).length >= 12;
  // The whole vault leaves Keyra only after a press (SPEC §12.3).
  const gate = usePressGate('backup');
  useEffect(() => {
    api
      .settings()
      .then((s) => setPasskeys(s.passkeysInBackup))
      .catch((e) => !isLockedError(e) && toast(errorText(e), 'error'));
  }, []);

  const download = async (partial = false) => {
    setLatest(null);
    setResult(null);
    setRefused(null);
    setBusy(true);
    try {
      const blob = await gate.run(() => api.backup(pass, partial));
      if (!blob) return;
      const d = new Date();
      const name = `keyra-backup-${partial ? 'partial-' : ''}${d.getFullYear()}${String(d.getMonth() + 1).padStart(2, '0')}${String(d.getDate()).padStart(2, '0')}.json`;
      const a = document.createElement('a');
      a.href = URL.createObjectURL(blob);
      a.download = name;
      document.body.appendChild(a);
      a.click();
      a.remove();
      setTimeout(() => URL.revokeObjectURL(a.href), 10000);
      if (!partial) setState({ backupAt: Math.floor(Date.now() / 1000) });
      setLatest(blob);
      toast(t('backupSaved'), 'ok');
      setPass('');
    } catch (e) {
      const code = e instanceof ApiError ? e.code : '';
      if (code === 'full' || (code === 'corrupt' && !partial)) setRefused(code);
      else if (!isLockedError(e)) toast(errorText(e), 'error');
    } finally {
      setBusy(false);
    }
  };

  if (gate.phase.kind === 'ready') {
    return (
      <Ready
        state="ready"
        deadline={gate.phase.deadline}
        total={gate.phase.total}
        title={t('backupPressTitle')}
        body={t('backupPressBody')}
        onCancel={gate.cancel}
      />
    );
  }

  return (
    <section class="group">
      <div class="card pad form">
        {passkeys !== null && <p class="callout">{t(passkeys ? 'backupBody' : 'backupBodyNoPasskeys')}</p>}
        <SecretField
          label={t('backupLabel')}
          value={pass}
          onValue={setPass}
          autocomplete="new-password"
          helper={
            <>
              <StrengthMeter value={pass} />
              {minHint(pass, 12) ?? t('backupHelper')}
            </>
          }
        />
        {refused === 'full' && <Notice tone="err">{t('backupTooBig')}</Notice>}
        <Button icon="download" full loading={busy} disabled={!ok} onClick={() => void download()}>
          {t('backupButton')}
        </Button>
        {latest && (
          <label>
            {t('verifyBackup')}
            <input type="file" accept=".json,application/json" disabled={result === 'backupChecking'}
              onChange={(event) => {
                const file = event.currentTarget.files?.[0];
                event.currentTarget.value = '';
                if (file) void compare(file);
              }} />
          </label>
        )}
        {result && <p role="status">{t(result)}</p>}
      </div>
      {refused === 'corrupt' && (
        <Alert
          title={t('backupPartialTitle')}
          body={t('backupPartialBody')}
          actions={[{ label: t('backupPartial'), variant: 'primary', run: () => void download(true) }]}
          onCancel={() => setRefused(null)}
        />
      )}
    </section>
  );
}

function RestorePart() {
  const [file, setFile] = useState<{ name: string; data: unknown } | null>(null);
  const [badFile, setBadFile] = useState(false);
  const [pass, setPass] = useState('');
  const [mode, setMode] = useState<'merge' | 'replace'>('merge');
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [full, setFull] = useState(false);
  const [confirm, setConfirm] = useState(false);
  const presence = usePresence('restore');

  useEffect(() => {
    const k = presence.phase.kind;
    if (k === 'done') {
      // Merge or replace: name how many accounts and passkeys Keyra holds now rather than
      // claim what the backup brought in (the press commits it; SPEC §5).
      void Promise.all([loadEntries(), api.passkeys().catch(() => null)]).then(([, pk]) => {
        const c = accountCount(getState().entries?.length ?? 0);
        const n = pk?.passkeys.length ?? 0;
        toast(n ? t('restoreReplacedPasskeys', { c, p: passkeyCount(n) }) : t('restoreReplaced', { c }), 'ok');
      });
      setPass('');
      setFile(null);
    } else if (k === 'failed') toast(t('restoreFailed'), 'error'); // passphrase and file were checked before the press
    else if (k === 'expired' || k === 'cancelled') toast(t('cancelled'));
  }, [presence.phase.kind]);

  const pick = async (f: File | undefined) => {
    setBadFile(false);
    setError(null);
    setFull(false);
    if (!f) return;
    try {
      setFile({ name: f.name, data: JSON.parse(await f.text()) });
    } catch {
      setFile(null);
      setBadFile(true);
    }
  };

  const restore = async () => {
    if (!file) return;
    setConfirm(false);
    setBusy(true);
    setError(null);
    setFull(false);
    const sent = Date.now();
    try {
      presence.watch(sent, await api.restore(pass, file.data, mode));
    } catch (e) {
      if (e instanceof ApiError && ['wrong', 'corrupt', 'invalid'].includes(e.code)) setError(t('restoreWrong'));
      else if (e instanceof ApiError && e.code === 'passkeys_full') setFull(true);
      else if (!isLockedError(e)) toast(errorText(e), 'error');
    } finally {
      setBusy(false);
    }
  };

  if (presence.phase.kind === 'ready') {
    return (
      <Ready
        state="ready"
        deadline={presence.phase.deadline}
        total={presence.phase.total}
        title={t('pressToConfirm')}
        body={t(mode === 'merge' ? 'mergeHelper' : 'replaceHelper')}
        onCancel={presence.abandon}
      />
    );
  }

  return (
    <section class="group">
      <div class="card pad form">
        <label class="btn btn-secondary btn-md btn-full file-btn">
          {file ? <span dir="ltr">{file.name}</span> : t('chooseBackup')}
          <input type="file" accept=".json,application/json" class="sr-only" onChange={(e) => void pick(e.currentTarget.files?.[0])} />
        </label>
        {badFile && <Notice tone="err">{t('restoreWrong')}</Notice>}
        <SecretField label={t('backupPassLabel')} value={pass} onValue={setPass} autocomplete="off" error={error} />
        <Segmented
          label={t('restoreHead')}
          options={[
            { value: 'merge', label: t('merge') },
            { value: 'replace', label: t('replace') },
          ]}
          value={mode}
          onChange={setMode}
        />
        <p class="field-help">{mode === 'merge' ? t('mergeHelper') : t('replaceHelper')}</p>
        {full && <Notice tone="err">{t('passkeysFull')}</Notice>}
        <Button
          icon="upload"
          full
          loading={busy}
          disabled={!file || !pass}
          onClick={() => (mode === 'replace' ? setConfirm(true) : void restore())}
        >
          {t('restore')}
        </Button>
      </div>
      {confirm && (
        <Alert
          title={t('replaceTitle')}
          body={t('replaceHelper')}
          actions={[{ label: t('replace'), variant: 'danger-confirm', run: () => void restore() }]}
          onCancel={() => setConfirm(false)}
        />
      )}
    </section>
  );
}
