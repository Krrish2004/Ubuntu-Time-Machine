import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { useNavigate, useSearchParams } from 'react-router-dom';
import {
  Alert, Box, Breadcrumbs, Button, Checkbox, CircularProgress, Dialog, DialogActions, DialogContent, DialogTitle, FormControlLabel,
  IconButton, LinearProgress, Link, List, ListItem, ListItemButton, ListItemIcon, ListItemText, Menu, MenuItem,
  Radio, RadioGroup, Stack, Switch, TextField, ThemeProvider, Tooltip, Typography,
} from '@mui/material';
import { Folder, History, InsertDriveFileOutlined, KeyboardArrowDown, KeyboardArrowUp, Link as LinkIcon, MoreHoriz } from '@mui/icons-material';
import { api, errorText, formatDate, formatSize } from '../api';
import TunnelScene from '../scene/TunnelScene';
import { makeTheme } from '../theme';
import Timeline from './Timeline';
import type { Backup, FileItem, FileVersion, Profile, Progress } from '../../shared';

/** What to restore: from which backup, and which paths. */
interface Pick { backup: Backup; paths: string[] }
interface Listing { exists: boolean; items: FileItem[] }

const theme = makeTheme(true);
const DEPTH = 5; // Windows that can be seen behind the front one
const NOW = 'now';

const files = (n: number, noun = 'file') => `${n.toLocaleString()} ${noun}${n === 1 ? '' : 's'}`;

/** Equal for two listings that show the same. The time of a folder is left out: it says little about its contents. */
const fingerprint = (l: Listing) => JSON.stringify([l.exists, l.items.map((f) => [f.name, f.type, f.type === 'file' ? [f.size, f.mtime] : f.target]).sort()]);

export default function BrowsePage() {
  const navigate = useNavigate();
  const [params, setParams] = useSearchParams();
  const [profiles, setProfiles] = useState<Profile[] | null>(null);
  const [backups, setBackups] = useState<Backup[] | null>(null); // newest first
  const [index, setIndex] = useState(0); // 0 is the computer now, 1 the latest backup
  const [path, setPath] = useState('/');
  const [listings, setListings] = useState<Record<string, Listing>>({});
  const [selected, setSelected] = useState<Set<string>>(new Set());
  const [highlight, setHighlight] = useState(true);
  const [error, setError] = useState('');
  const [message, setMessage] = useState('');
  const [busy, setBusy] = useState('');
  const [menu, setMenu] = useState<HTMLElement | null>(null);
  const [restore, setRestore] = useState<Pick | null>(null);
  const [historyOf, setHistoryOf] = useState<string | null>(null);
  const [toDelete, setToDelete] = useState<Backup | null>(null);
  const trip = useRef(0); // Changes with every move, so that a search that is no longer wanted stops

  useEffect(() => { api.profiles().then(setProfiles, (e) => setError(errorText(e))); }, []);
  const profile = profiles?.find((p) => p.id === params.get('profile')) ?? profiles?.[0];

  const loadBackups = useCallback(async (id: string) => {
    try {
      setBackups((await api.backups(id)).reverse());
      setError('');
    } catch (e) {
      setBackups([]);
      setError(errorText(e));
    }
  }, []);
  useEffect(() => {
    if (!profile) return;
    trip.current += 1;
    setBackups(null);
    setListings({});
    setIndex(0);
    setSelected(new Set());
    setPath(profile.sourcePaths[0]);
    void loadBackups(profile.id);
  }, [profile?.id, loadBackups]); // eslint-disable-line react-hooks/exhaustive-deps

  const steps = useMemo(() => [NOW, ...(backups ?? []).map((b) => b.id)], [backups]);
  const at = Math.min(index, steps.length - 1);
  const backup = at ? backups?.[at - 1] : undefined;
  const listing = listings[`${steps[at]} ${path}`];
  const live = listings[`${NOW} ${path}`];

  const fetchListing = useCallback(async (step: string, folder: string): Promise<Listing> => {
    const r = step === NOW ? await window.desktop.listFolder(folder) : await api.browse(step, folder);
    const items = [...r.items].sort((a, b) => Number(b.type === 'directory') - Number(a.type === 'directory') || a.name.localeCompare(b.name));
    const l = { exists: r.exists, items };
    setListings((old) => ({ ...old, [`${step} ${folder}`]: l }));
    return l;
  }, []);
  useEffect(() => {
    if (!profile) return;
    if (!live) void fetchListing(NOW, path);
    if (!listing && at) fetchListing(steps[at], path).catch((e) => setError(errorText(e)));
  }, [steps, at, path, profile?.id]); // eslint-disable-line react-hooks/exhaustive-deps

  const go = (to: string) => { trip.current += 1; setPath(to); setSelected(new Set()); setMessage(''); };
  const travel = (to: number) => {
    trip.current += 1;
    setIndex(Math.max(0, Math.min(steps.length - 1, to)));
    setSelected(new Set());
    setMessage('');
    setMenu(null);
  };
  /** To the nearest backup in which this folder looks different, like the arrows in Time Machine. */
  const travelToChange = async (direction: 1 | -1) => {
    const mine = trip.current += 1;
    setMessage('');
    setBusy('Looking for a change');
    try {
      const get = async (i: number) => listings[`${steps[i]} ${path}`] ?? fetchListing(steps[i], path);
      const here = fingerprint(await get(at));
      for (let i = at + direction; i >= 0 && i < steps.length; i += direction) {
        const found = fingerprint(await get(i)) !== here; // eslint-disable-line no-await-in-loop
        if (mine !== trip.current) return;
        if (found) { travel(i); return; }
      }
      setMessage(direction === 1 ? 'This folder is the same in all older backups.' : 'This folder has not changed since.');
    } catch (e) { setError(errorText(e)); } finally { setBusy(''); }
  };
  const toggle = (p: string) => setSelected((old) => {
    const next = new Set(old);
    if (!next.delete(p)) next.add(p);
    return next;
  });
  const verify = async (b: Backup) => {
    setMenu(null);
    setBusy('Checking every file in this backup');
    setMessage('');
    try {
      const r = await api.verify(b.id);
      if (r.damaged.length) setError(`${files(r.damaged.length, 'damaged file')}, for example ${r.damaged[0]}. The next backup stores damaged files again.`);
      else setMessage(`This backup is intact. ${files(r.files)} checked.`);
    } catch (e) { setError(errorText(e)); }
    setBusy('');
  };
  const remove = async (b: Backup) => {
    setToDelete(null);
    try { await api.deleteBackup(b.id); travel(0); await loadBackups(b.profileId); } catch (e) { setError(errorText(e)); }
  };
  const finishRestore = () => { setRestore(null); setSelected(new Set()); void fetchListing(NOW, path); };

  const difference = (f: FileItem): string => {
    if (!highlight || !at || !live) return '';
    const now = live.items.find((x) => x.name === f.name);
    if (!now) return 'Not there now';
    return f.type !== now.type || (f.type === 'file' && (f.size !== now.size || f.mtime !== now.mtime)) || f.target !== now.target ? 'Changed since' : '';
  };
  // On the window, because nothing has the focus at first. Dialogs and menus keep their own Escape key.
  const covered = !!(restore || historyOf || toDelete || menu);
  useEffect(() => {
    const leave = (e: KeyboardEvent) => { if (e.key === 'Escape' && !covered) navigate('/'); };
    window.addEventListener('keydown', leave);
    return () => window.removeEventListener('keydown', leave);
  }, [covered, navigate]);

  const crumbs = path.split('/').filter(Boolean);
  const folderName = crumbs[crumbs.length - 1] ?? 'Computer';
  const times = useMemo(() => (backups ?? []).map((b) => b.time), [backups]);
  const label = (i: number) => (i ? formatDate(times[i - 1]) : 'Now');

  const front = (
    <>
      <Stack direction="row" alignItems="center" spacing={1} sx={{ px: 2.5, pt: 1.5, pb: 1 }}>
        <Box sx={{ flex: 1, minWidth: 0 }}>
          <Typography variant="h3" component="h1">{label(at)}</Typography>
          <Breadcrumbs maxItems={5} sx={{ fontSize: 14 }}>
            <Link component="button" underline="hover" onClick={() => go('/')}>Computer</Link>
            {crumbs.map((c, i) => (i === crumbs.length - 1
              ? <Typography key={i} variant="body2" color="text.primary">{c}</Typography>
              : <Link key={i} component="button" underline="hover" onClick={() => go('/' + crumbs.slice(0, i + 1).join('/'))}>{c}</Link>))}
          </Breadcrumbs>
        </Box>
        {backup && <Tooltip title="More"><IconButton aria-label="More actions for this backup" onClick={(e) => setMenu(e.currentTarget)}><MoreHoriz /></IconButton></Tooltip>}
      </Stack>
      <List dense sx={{ flex: 1, overflow: 'auto', py: 0, borderTop: 1, borderColor: 'divider' }}>
        {listing && !listing.exists && <ListItem><ListItemText primary={at ? 'This folder did not exist yet, or was not included, in this backup.' : 'This folder is no longer on this computer. Go back in time to find it.'} /></ListItem>}
        {listing?.exists && !listing.items.length && <ListItem><ListItemText primary="This folder is empty." /></ListItem>}
        {listing?.items.map((f) => {
          const changed = difference(f);
          return (
            <ListItem key={f.path} disablePadding sx={changed ? { bgcolor: 'rgba(244,123,82,.13)' } : undefined} secondaryAction={!!at && f.type === 'file' && (
              <Tooltip title="Other versions"><IconButton edge="end" aria-label={`Versions of ${f.name}`} onClick={() => setHistoryOf(f.path)}><History /></IconButton></Tooltip>
            )}>
              {!!at && <Checkbox checked={selected.has(f.path)} onChange={() => toggle(f.path)} inputProps={{ 'aria-label': `Select ${f.name}` }} sx={{ ml: 1.25 }} />}
              <ListItemButton onClick={() => { if (f.type === 'directory') go(f.path); else if (at) toggle(f.path); }} sx={{ pl: at ? 1 : 2.5 }}>
                <ListItemIcon sx={{ minWidth: 38 }}>
                  {f.type === 'directory' ? <Folder color="primary" /> : f.type === 'link' ? <LinkIcon /> : <InsertDriveFileOutlined />}
                </ListItemIcon>
                <ListItemText primary={f.name} primaryTypographyProps={{ noWrap: true, fontSize: 15 }}
                  secondary={f.type === 'file' ? `${formatSize(f.size)}, changed ${formatDate(f.mtime)}` : f.type === 'link' ? `Link to ${f.target}` : undefined} />
                {changed && <Typography variant="body2" color="primary" sx={{ pr: 3, flexShrink: 0 }}>{changed}</Typography>}
              </ListItemButton>
            </ListItem>
          );
        })}
      </List>
    </>
  );

  return (
    <ThemeProvider theme={theme}>
      <Box sx={{ position: 'relative', height: '100%', overflow: 'hidden', colorScheme: 'dark', color: 'text.primary', display: 'grid', gridTemplateRows: 'minmax(0, 1fr) auto' }}>
        <TunnelScene position={at} />

        <Box sx={{ position: 'relative', display: 'grid', gridTemplateColumns: 'minmax(0, 1fr) 56px 168px', minHeight: 0 }}>
          {/* The windows: this folder in each backup, one behind the other. */}
          <Box sx={{ position: 'relative', minWidth: 0, perspective: '1500px', perspectiveOrigin: '50% 10%' }}>
            {!!backups?.length && steps.map((step, i) => {
              const depth = i - at;
              if (depth < -1 || depth > DEPTH) return null;
              return (
                <Box key={step} component={depth ? 'div' : 'main'} aria-hidden={depth ? true : undefined}
                  sx={{
                    position: 'absolute', inset: '128px 24px 20px 48px', maxWidth: 860, mx: 'auto', display: 'flex', flexDirection: 'column', overflow: 'hidden',
                    bgcolor: depth > 0 ? '#3A1A2C' : 'background.paper', borderRadius: '14px', border: '1px solid rgba(246,234,240,.16)',
                    boxShadow: '0 24px 60px rgba(10,0,6,.5)', pointerEvents: depth ? 'none' : 'auto',
                    transition: 'transform .5s cubic-bezier(.2,.8,.2,1), opacity .35s, background-color .5s', '@media (prefers-reduced-motion: reduce)': { transition: 'none' },
                  }}
                  style={{
                    zIndex: 100 - i, opacity: depth < 0 ? 0 : 1 - depth * 0.15, visibility: depth < 0 ? 'hidden' : 'visible',
                    transform: depth < 0 ? 'translate3d(0, 90px, 420px)' : `translate3d(0, ${-34 * depth}px, ${-130 * depth}px)`,
                  }}>
                  {depth ? <Typography variant="body2" sx={{ px: 2.5, py: 0.75 }}>{label(i)}</Typography> : front}
                </Box>
              );
            })}
            {!backups && !error && profiles?.length !== 0 && <CircularProgress sx={{ position: 'absolute', top: '45%', left: '50%' }} />}
            {(profiles?.length === 0 || (backups?.length === 0 && !error)) && (
              <Box sx={{ position: 'absolute', inset: 0, display: 'grid', placeContent: 'center', textAlign: 'center', p: 4 }}>
                <Typography variant="h1">No backups to go back to yet</Typography>
                <Typography color="text.secondary" sx={{ mt: 2 }}>{profiles?.length ? 'Make the first backup of this profile on the Overview page.' : 'Create a profile and make a backup first.'}</Typography>
              </Box>
            )}
            <Stack spacing={1} sx={{ position: 'absolute', top: 16, left: 48, right: 24, zIndex: 200, maxWidth: 860, mx: 'auto' }}>
              {error && <Alert severity="error" variant="filled" onClose={() => setError('')}>{error}</Alert>}
              {message && <Alert severity="info" variant="filled" sx={{ bgcolor: '#F6EAF0', color: '#2A0F1F', '& .MuiAlert-icon': { color: 'inherit' } }} onClose={() => setMessage('')}>{message}</Alert>}
            </Stack>
          </Box>

          <Stack justifyContent="center" spacing={1}>
            <Tooltip title="Previous change in this folder" placement="top"><span>
              <IconButton aria-label="Previous change" disabled={at >= steps.length - 1 || !!busy} onClick={() => travelToChange(1)} sx={{ bgcolor: 'rgba(246,234,240,.12)' }}><KeyboardArrowUp /></IconButton>
            </span></Tooltip>
            <Tooltip title="Next change in this folder" placement="bottom"><span>
              <IconButton aria-label="Next change" disabled={!at || !!busy} onClick={() => travelToChange(-1)} sx={{ bgcolor: 'rgba(246,234,240,.12)' }}><KeyboardArrowDown /></IconButton>
            </span></Tooltip>
          </Stack>
          <Box sx={{ py: 5, pr: 2.5, background: 'linear-gradient(to right, transparent, #14040E 35%)' }}>{!!backups?.length && <Timeline times={times} index={at} onChange={(i) => { if (i !== at) travel(i); }} />}</Box>
        </Box>

        <Stack component="footer" direction="row" alignItems="center" spacing={2} sx={{ position: 'relative', px: 3, py: 1.5, bgcolor: 'rgba(20,4,14,.82)', borderTop: 1, borderColor: 'divider' }}>
          <Button color="inherit" variant="outlined" onClick={() => navigate('/')}>Done</Button>
          {!!profiles && profiles.length > 1 && profile && (
            <TextField select size="small" label="Profile" value={profile.id} onChange={(e) => setParams({ profile: e.target.value })} sx={{ minWidth: 160 }}>
              {profiles.map((p) => <MenuItem key={p.id} value={p.id}>{p.name}</MenuItem>)}
            </TextField>
          )}
          <FormControlLabel control={<Switch checked={highlight} onChange={(e) => setHighlight(e.target.checked)} />} label="Highlight changes" />
          <Typography variant="body2" color="text.secondary" role="status" sx={{ flex: 1, textAlign: 'right' }} noWrap>
            {busy || (selected.size ? `${selected.size} selected` : at ? '' : 'Go back in time to restore')}
          </Typography>
          <Button variant="contained" disabled={!backup || !listing?.exists} onClick={() => backup && setRestore({ backup, paths: selected.size ? [...selected] : [path] })} sx={{ maxWidth: 320 }}>
            <Box component="span" sx={{ overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap' }}>{selected.size ? 'Restore' : `Restore all of ${folderName}`}</Box>
          </Button>
        </Stack>
      </Box>

      <Menu anchorEl={menu} open={!!menu} onClose={() => setMenu(null)}>
        <MenuItem disabled={!!busy} onClick={() => backup && verify(backup)}>Verify this backup</MenuItem>
        <MenuItem onClick={() => { setMenu(null); setToDelete(backup ?? null); }}>Delete this backup</MenuItem>
      </Menu>
      {restore && <RestoreDialog pick={restore} onClose={finishRestore} />}
      {historyOf && profile && (
        <VersionsDialog profileId={profile.id} path={historyOf} onClose={() => setHistoryOf(null)}
          onPick={(v) => { setHistoryOf(null); setRestore({ backup: { id: v.backupId, profileId: profile.id, time: v.backupTime }, paths: [v.path] }); }} />
      )}
      <Dialog open={!!toDelete} onClose={() => setToDelete(null)}>
        <DialogTitle>Delete this backup?</DialogTitle>
        <DialogContent>File versions that exist only in the backup of {formatDate(toDelete?.time ?? 0)} are lost for good. Other backups are not affected.</DialogContent>
        <DialogActions>
          <Button onClick={() => setToDelete(null)}>Cancel</Button>
          <Button color="error" onClick={() => toDelete && remove(toDelete)}>Delete backup</Button>
        </DialogActions>
      </Dialog>
    </ThemeProvider>
  );
}

function VersionsDialog({ profileId, path, onPick, onClose }: {
  profileId: string; path: string; onPick: (v: FileVersion) => void; onClose: () => void;
}) {
  const [versions, setVersions] = useState<FileVersion[] | null>(null);
  const [error, setError] = useState('');
  useEffect(() => { api.history(profileId, path).then((v) => setVersions(v.reverse()), (e) => setError(errorText(e))); }, [profileId, path]);
  return (
    <Dialog open onClose={onClose} fullWidth maxWidth="sm">
      <DialogTitle>Versions of {path.split('/').pop()}</DialogTitle>
      <DialogContent>
        {error && <Alert severity="error">{error}</Alert>}
        {!versions && !error && <LinearProgress />}
        <List dense>
          {versions?.map((v) => (
            <ListItem key={v.backupId} secondaryAction={<Button onClick={() => onPick(v)}>Restore</Button>}>
              <ListItemText primary={`Changed ${formatDate(v.mtime)}`} secondary={`${formatSize(v.size)}, first backed up ${formatDate(v.backupTime)}`} />
            </ListItem>
          ))}
        </List>
      </DialogContent>
      <DialogActions><Button onClick={onClose}>Close</Button></DialogActions>
    </Dialog>
  );
}

function RestoreDialog({ pick, onClose }: { pick: Pick; onClose: () => void }) {
  const [target, setTarget] = useState(''); // empty = original location
  const [conflict, setConflict] = useState('rename');
  const [running, setRunning] = useState(false);
  const [progress, setProgress] = useState<Progress | null>(null);
  const [result, setResult] = useState<{ severity: 'success' | 'warning' | 'error'; text: string; errors: string[] } | null>(null);
  useEffect(() => window.desktop.onRestoreProgress(setProgress), []);

  const choose = async () => {
    const [folder] = await window.desktop.selectFolders(false);
    if (folder) setTarget(folder);
  };
  const start = async () => {
    setRunning(true);
    const r = await window.desktop.restore([
      '--backup-id', pick.backup.id, '--conflict', conflict,
      ...pick.paths.flatMap((p) => ['--path', p]), ...(target ? ['--target-path', target] : []),
    ]);
    setRunning(false);
    if (!r.ok) setResult({ severity: 'error', text: r.error === 'Stopped' ? 'Restore stopped. Files restored so far were kept.' : r.error, errors: [] });
    else {
      const { restoredFiles, skippedFiles, errorCount, errors } = r.data;
      setResult({
        severity: errorCount ? 'warning' : 'success',
        text: `Restored ${files(restoredFiles)}.${skippedFiles ? ` Skipped ${files(skippedFiles)} that already existed.` : ''}${errorCount ? ` ${errorCount} could not be restored:` : ''}`,
        errors: errors.slice(0, 10),
      });
    }
  };

  return (
    <Dialog open onClose={running ? undefined : onClose} fullWidth maxWidth="sm">
      <DialogTitle>Restore {pick.paths.length === 1 ? pick.paths[0].split('/').pop() || 'everything' : `${pick.paths.length} items`}</DialogTitle>
      <DialogContent>
        <Typography color="text.secondary" gutterBottom>From the backup of {formatDate(pick.backup.time)}</Typography>
        {result ? (
          <Alert severity={result.severity}>
            {result.text}
            {result.errors.map((e) => <Typography key={e} variant="body2" sx={{ wordBreak: 'break-word' }}>{e}</Typography>)}
          </Alert>
        ) : running ? (
          <Box sx={{ py: 2 }}>
            <LinearProgress variant={progress ? 'determinate' : 'indeterminate'} value={progress?.percentComplete ?? 0} aria-label="Restore progress" />
            <Typography variant="body2" noWrap sx={{ mt: 1 }}>{progress?.currentFile || 'Preparing'}</Typography>
          </Box>
        ) : (
          <>
            <Typography variant="subtitle2" component="h4" sx={{ mt: 1 }}>Where to</Typography>
            <RadioGroup value={target ? 'other' : 'original'} onChange={(e) => { if (e.target.value === 'original') setTarget(''); else void choose(); }}>
              <FormControlLabel value="original" control={<Radio />} label="Original location" />
              <FormControlLabel value="other" control={<Radio onClick={() => { if (target) void choose(); }} />} label={target ? `Another folder: ${target}` : 'Another folder…'} />
            </RadioGroup>
            <Typography variant="subtitle2" component="h4" sx={{ mt: 2 }}>If a file already exists</Typography>
            <RadioGroup value={conflict} onChange={(e) => setConflict(e.target.value)}>
              <FormControlLabel value="rename" control={<Radio />} label="Keep both (the restored file gets a new name)" />
              <FormControlLabel value="skip" control={<Radio />} label="Keep the existing file" />
              <FormControlLabel value="overwrite" control={<Radio />} label="Replace it with the backup" />
            </RadioGroup>
          </>
        )}
      </DialogContent>
      <DialogActions>
        {running ? <Button onClick={() => void window.desktop.cancelRestore()}>Stop</Button>
          : result ? <Button onClick={onClose}>Done</Button>
          : <><Button onClick={onClose}>Cancel</Button><Button variant="contained" onClick={start}>Restore</Button></>}
      </DialogActions>
    </Dialog>
  );
}
