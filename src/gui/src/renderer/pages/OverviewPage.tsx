import { ReactNode, useCallback, useEffect, useState } from 'react';
import { useNavigate } from 'react-router-dom';
import { Alert, Box, Button, ButtonBase, LinearProgress, Stack, ThemeProvider, Typography } from '@mui/material';
import { api, errorText, formatDate, formatRelative, formatSize } from '../api';
import ClockScene from '../scene/ClockScene';
import { DEEP, makeTheme } from '../theme';
import type { ProfileStatus, Progress } from '../../shared';
import driveOn from '../../../assets/drive.png';

const PHASES: Record<Progress['phase'], string> = {
  scanning: 'Looking for changes', copying: 'Backing up', verifying: 'Checking the new files', restoring: 'Restoring',
};
const heroTheme = makeTheme(true);

function headline(s: ProfileStatus): string {
  if (s.running) return s.progress && s.progress.phase !== 'scanning' ? `Backing up, ${Math.floor(s.progress.percentComplete)}%` : 'Looking for changes';
  if (!s.connected) return 'The backup disk is not available';
  if (s.lastError) return 'The last backup failed';
  return s.lastSuccess ? `Backed up ${formatRelative(s.lastSuccess)}` : 'Ready for the first backup';
}

export default function OverviewPage() {
  const navigate = useNavigate();
  const [status, setStatus] = useState<ProfileStatus[] | null>(null);
  const [chosen, setChosen] = useState('');
  const [error, setError] = useState('');
  const refresh = useCallback(() => api.status().then((s) => { setStatus(s); setError(''); }, (e) => setError(errorText(e))), []);
  const busy = !!status?.some((s) => s.running);

  useEffect(() => {
    void refresh();
    const timer = setInterval(refresh, busy ? 1000 : 5000);
    return () => clearInterval(timer);
  }, [refresh, busy]);

  const start = async (ids: string[]) => {
    await Promise.all(ids.map((id) => window.desktop.startBackup(id)));
    setTimeout(refresh, 400);
  };
  const stop = (id: string) => api.stopBackup(id).then(refresh, (e) => setError(errorText(e)));

  const s = status?.find((x) => x.id === chosen) ?? status?.find((x) => x.running) ?? status?.[0];
  const p = s?.running ? s.progress : null;
  return (
    <Box sx={{ minHeight: '100%', display: 'flex', flexDirection: 'column' }}>
      <ThemeProvider theme={heroTheme}>
        <Box component="section" sx={{
          position: 'relative', flex: '1 1 auto', minHeight: 400, color: 'text.primary', overflow: 'hidden',
          background: `radial-gradient(ellipse 60% 90% at 72% 50%, #6B2450 0%, #451536 45%, ${DEEP} 100%)`,
          display: 'grid', gridTemplateColumns: 'minmax(320px, 5fr) 6fr', alignItems: 'center',
        }}>
          <Box sx={{ pl: { xs: 4, md: 7 }, py: 5, minWidth: 0 }}>
            {!status && !error && <LinearProgress sx={{ maxWidth: 240 }} />}
            {status && !s && (
              <>
                <Typography variant="h1">Set up your first backup</Typography>
                <Typography color="text.secondary" sx={{ mt: 2, mb: 3, maxWidth: '42ch' }}>
                  Choose the folders to protect and a disk to keep the backups on. After that, backups run by themselves.
                </Typography>
                <Button variant="contained" size="large" onClick={() => navigate('/profiles/new')}>Create a profile</Button>
              </>
            )}
            {s && (
              <>
                <Typography variant="h1" aria-live={s.running ? 'off' : 'polite'}>{headline(s)}</Typography>
                <Typography color="text.secondary" sx={{ mt: 1.5, overflowWrap: 'anywhere' }}>{s.name}, to {s.destinationPath}</Typography>
                {p ? (
                  <Box sx={{ mt: 3 }}>
                    <LinearProgress variant={p.phase === 'scanning' ? 'indeterminate' : 'determinate'} value={p.percentComplete}
                      aria-label="Backup progress" sx={{ height: 8, borderRadius: 4 }} />
                    <Typography variant="body2" sx={{ mt: 1 }}>
                      {PHASES[p.phase]}{p.phase === 'scanning' ? `: ${p.totalFiles.toLocaleString()} files found` : `: ${formatSize(p.processedBytes)} of ${formatSize(p.totalBytes)}`}
                    </Typography>
                    <Typography variant="body2" color="text.secondary" noWrap>{p.currentFile || '\u00a0'}</Typography>
                  </Box>
                ) : (!s.connected || s.lastError) && (
                  <Typography sx={{ mt: 2, maxWidth: '46ch' }}>{s.connected ? s.lastError : s.message}</Typography>
                )}
                {!s.running && s.latest?.status === 'partial' && (
                  <Typography sx={{ mt: 2, maxWidth: '46ch' }}>{s.latest.errorCount} items could not be read in the latest backup. The log lists them.</Typography>
                )}
                <Stack direction="row" spacing={1.5} sx={{ mt: 3.5 }}>
                  {s.running
                    ? <Button variant="outlined" size="large" onClick={() => stop(s.id)}>Stop</Button>
                    : <Button variant="contained" size="large" onClick={() => start([s.id])} disabled={!s.connected}>Back up now</Button>}
                  <Button size="large" color="inherit" onClick={() => navigate(`/browse?profile=${s.id}`)} disabled={!s.connected || !s.backupCount}>Go back in time</Button>
                </Stack>
              </>
            )}
          </Box>
          <Box sx={{ position: 'relative', alignSelf: 'stretch', minWidth: 0 }}>
            <Box sx={{ position: 'absolute', inset: 0 }}>
              <ClockScene time={s?.lastSuccess ?? 0} backups={s && (s.connected || !s.lastSuccess) ? s.backupCount : 5} connected={s ? s.connected : true}
                running={!!s?.running} percent={p && p.phase !== 'scanning' ? p.percentComplete : 0}
                label={s?.lastSuccess ? `Clock showing the time of the latest backup, ${formatDate(s.lastSuccess)}` : 'A clock on a stack of backups, above a disk'} />
            </Box>
          </Box>
        </Box>
      </ThemeProvider>

      {error && <Alert severity="error" sx={{ m: 3 }}>{error}</Alert>}
      {s && <Facts s={s} />}
      {!!status && status.length > 1 && s && (
        <Box component="section" sx={{ px: { xs: 4, md: 7 }, pb: 4 }}>
          <Stack direction="row" justifyContent="space-between" alignItems="center" sx={{ mb: 1 }}>
            <Typography variant="h3">All profiles</Typography>
            <Button disabled={busy} onClick={() => start(status.filter((x) => x.connected).map((x) => x.id))}>Back up all now</Button>
          </Stack>
          {status.map((x) => (
            <ButtonBase key={x.id} aria-pressed={x.id === s.id} onClick={() => setChosen(x.id)} sx={{
              width: '100%', justifyContent: 'flex-start', textAlign: 'left', gap: 2, px: 1.5, py: 1, borderRadius: '12px', font: 'inherit',
              bgcolor: x.id === s.id ? 'action.selected' : 'transparent', '&:hover': { bgcolor: 'action.hover' },
              '&.Mui-focusVisible': { outline: '2px solid', outlineColor: 'primary.main' },
            }}>
              <Box component="img" src={driveOn} alt="" sx={{ width: 60, opacity: x.connected ? 1 : 0.35 }} />
              <Box sx={{ flex: 1, minWidth: 0 }}>
                <Typography fontWeight={500} noWrap>{x.name}</Typography>
                <Typography variant="body2" color="text.secondary" noWrap>{x.destinationPath}</Typography>
              </Box>
              <Typography variant="body2" color={x.lastError && x.connected ? 'error' : 'text.secondary'}>{headline(x)}</Typography>
            </ButtonBase>
          ))}
        </Box>
      )}
    </Box>
  );
}

function Fact({ label, value, note }: { label: string; value: string; note?: ReactNode }) {
  return (
    <Box sx={{ minWidth: 0 }}>
      <Typography component="dt" variant="body2" color="text.secondary">{label}</Typography>
      <Box component="dd" sx={{ m: 0 }}>
        <Typography sx={{ fontSize: '1.1875rem', fontWeight: 500, mt: 0.25 }}>{value}</Typography>
        <Typography variant="body2" color="text.secondary" component="div">{note}</Typography>
      </Box>
    </Box>
  );
}

function Facts({ s }: { s: ProfileStatus }) {
  const used = s.totalSpace ? 100 * (1 - (s.freeSpace ?? 0) / s.totalSpace) : 0;
  const soon = s.nextRun * 1000 <= Date.now();
  return (
    <Box component="dl" sx={{ m: 0, px: { xs: 4, md: 7 }, py: 3.5, display: 'grid', gridTemplateColumns: { xs: 'repeat(2, 1fr)', md: 'repeat(4, 1fr)' }, gap: 3 }}>
      <Fact label="Latest backup" value={s.lastSuccess ? formatDate(s.lastSuccess) : 'None yet'} />
      <Fact label="Next backup" value={!s.scheduleEnabled ? 'When you ask' : !s.connected ? 'When connected' : soon ? 'In a moment' : formatDate(s.nextRun)}
        note={!s.scheduleEnabled ? 'Automatic backups are off' : s.connected && !soon ? formatRelative(s.nextRun) : ''} />
      <Fact label="Backups" value={s.connected ? s.backupCount.toLocaleString() : 'Unknown'} note={s.connected && s.oldest ? `Since ${formatDate(s.oldest)}` : ''} />
      <Fact label="Backup disk" value={s.connected && s.totalSpace !== undefined ? `${formatSize(s.freeSpace)} free` : 'Not connected'}
        note={s.connected && s.totalSpace !== undefined && (
          <>
            of {formatSize(s.totalSpace)}
            <LinearProgress variant="determinate" value={used} color={used > 95 ? 'error' : 'secondary'} aria-label="Disk space used" sx={{ mt: 0.75, height: 6, borderRadius: 3 }} />
          </>
        )} />
    </Box>
  );
}
