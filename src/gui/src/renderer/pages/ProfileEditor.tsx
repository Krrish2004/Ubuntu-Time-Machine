import { useEffect, useState } from 'react';
import { useNavigate, useParams } from 'react-router-dom';
import {
  Alert, Button, Dialog, DialogActions, DialogContent, DialogTitle, FormControlLabel, IconButton, LinearProgress,
  List, ListItem, ListItemText, MenuItem, Stack, Switch, TextField, Typography,
} from '@mui/material';
import { Close } from '@mui/icons-material';
import { api, errorText } from '../api';
import { Page, Section } from '../components';
import type { Profile } from '../../shared';

const EMPTY: Profile = {
  id: '', name: '', sourcePaths: [], destinationPath: '', excludePatterns: [], useStandardExclusions: true,
  compressionLevel: 0, encryptionEnabled: false, verifyAfterBackup: true,
  schedule: { enabled: true, frequency: 'hourly', time: '02:00', dayOfWeek: 0, dayOfMonth: 1 },
  retention: { autoDelete: true, keepHourly: 24, keepDaily: 30, keepWeekly: 52, keepMonthly: 24, keepYearly: 10 },
};
const DAYS = ['Sunday', 'Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday'];
const KEEP: { key: 'keepHourly' | 'keepDaily' | 'keepWeekly' | 'keepMonthly' | 'keepYearly'; label: string }[] = [
  { key: 'keepHourly', label: 'Everything, hours' }, { key: 'keepDaily', label: 'Daily, days' },
  { key: 'keepWeekly', label: 'Weekly, weeks' }, { key: 'keepMonthly', label: 'Monthly, months' }, { key: 'keepYearly', label: 'Yearly, years' },
];

function PathList({ paths, onRemove }: { paths: string[]; onRemove: (p: string) => void }) {
  if (!paths.length) return null;
  return (
    <List dense disablePadding sx={{ width: '100%' }}>
      {paths.map((p) => (
        <ListItem key={p} disableGutters secondaryAction={<IconButton edge="end" size="small" aria-label={`Remove ${p}`} onClick={() => onRemove(p)}><Close fontSize="small" /></IconButton>}>
          <ListItemText primary={p} primaryTypographyProps={{ sx: { wordBreak: 'break-all' } }} />
        </ListItem>
      ))}
    </List>
  );
}

export default function ProfileEditor() {
  const { id = 'new' } = useParams();
  const isNew = id === 'new';
  const navigate = useNavigate();
  const [p, setP] = useState<Profile | null>(isNew ? EMPTY : null);
  const [pattern, setPattern] = useState('');
  const [passphrase, setPassphrase] = useState('');
  const [repeat, setRepeat] = useState('');
  const [error, setError] = useState('');
  const [notice, setNotice] = useState('');
  const [saving, setSaving] = useState(false);
  const [confirmDelete, setConfirmDelete] = useState(false);

  useEffect(() => {
    if (isNew) { setP(EMPTY); return; }
    api.profiles().then((all) => {
      const found = all.find((x) => x.id === id);
      if (found) setP(found); else setError('This profile no longer exists.');
    }, (e) => setError(errorText(e)));
  }, [id, isNew]);

  if (!p) return error ? <Alert severity="error">{error}</Alert> : <LinearProgress />;
  const set = (change: Partial<Profile>) => setP({ ...p, ...change });
  const setSchedule = (change: Partial<Profile['schedule']>) => set({ schedule: { ...p.schedule, ...change } });
  const setRetention = (change: Partial<Profile['retention']>) => set({ retention: { ...p.retention, ...change } });

  const problem = !p.name.trim() ? 'Enter a name.'
    : !p.sourcePaths.length ? 'Add at least one folder to back up.'
    : !p.destinationPath ? 'Choose where to keep the backups.'
    : p.encryptionEnabled && !p.hasPassphrase && !passphrase ? 'Enter a passphrase for the encrypted backups.'
    : p.encryptionEnabled && passphrase && passphrase.length < 8 ? 'The passphrase needs at least 8 characters.'
    : p.encryptionEnabled && passphrase !== repeat ? 'The passphrases do not match.' : '';

  const addPattern = () => {
    const v = pattern.trim();
    if (v && !p.excludePatterns.includes(v)) set({ excludePatterns: [...p.excludePatterns, v] });
    setPattern('');
  };
  const save = async () => {
    setSaving(true);
    setError('');
    try {
      const saved = await api.saveProfile({ ...p, name: p.name.trim() });
      setP({ ...saved, hasPassphrase: p.hasPassphrase }); // A retry must update this profile, not add another.
      if (p.encryptionEnabled && passphrase) await api.setPassphrase(saved.id, passphrase);
      if (p.schedule.enabled && !(await api.service('status')).active) await api.service('enable');
      navigate('/');
    } catch (e) { setError(errorText(e)); }
    setSaving(false);
  };
  const remove = async () => {
    setConfirmDelete(false);
    try { await api.deleteProfile(p.id); navigate('/profiles'); } catch (e) { setError(errorText(e)); }
  };
  const acceptDisk = () => api.resetDestination(p.id).then(() => setNotice('The next backup will use the disk that is connected then.'), (e) => setError(errorText(e)));

  return (
    <Page title={isNew ? 'New profile' : p.name || 'Profile'}>
        <Section title="Name" help="For example Home folder or Photos.">
          <TextField label="Name" value={p.name} onChange={(e) => set({ name: e.target.value })} fullWidth />
        </Section>

        <Section title="Folders to back up">
          <PathList paths={p.sourcePaths} onRemove={(x) => set({ sourcePaths: p.sourcePaths.filter((s) => s !== x) })} />
          <Button variant="outlined" onClick={async () => {
            const picked = await window.desktop.selectFolders(true);
            set({ sourcePaths: [...new Set([...p.sourcePaths, ...picked])] });
          }}>Add folder</Button>
        </Section>

        <Section title="Keep backups on" help="Use an external or network disk. A copy on the same disk does not survive a disk failure.">
          {p.destinationPath && <Typography sx={{ wordBreak: 'break-all' }}>{p.destinationPath}</Typography>}
          <Stack direction="row" spacing={1}>
            <Button variant="outlined" onClick={async () => {
              const [picked] = await window.desktop.selectFolders(false);
              if (picked) set({ destinationPath: picked });
            }}>{p.destinationPath ? 'Change' : 'Choose folder'}</Button>
            {!isNew && <Button onClick={acceptDisk}>I replaced the disk</Button>}
          </Stack>
          {notice && <Alert severity="success">{notice}</Alert>}
        </Section>

        <Section title="Schedule">
          <FormControlLabel control={<Switch checked={p.schedule.enabled} onChange={(e) => setSchedule({ enabled: e.target.checked })} />} label="Back up automatically" />
          {p.schedule.enabled && (
            <Stack direction="row" spacing={2} useFlexGap flexWrap="wrap">
              <TextField select size="small" label="How often" value={p.schedule.frequency} sx={{ width: 140 }}
                onChange={(e) => setSchedule({ frequency: e.target.value as Profile['schedule']['frequency'] })}>
                <MenuItem value="hourly">Every hour</MenuItem><MenuItem value="daily">Every day</MenuItem>
                <MenuItem value="weekly">Every week</MenuItem><MenuItem value="monthly">Every month</MenuItem>
              </TextField>
              {p.schedule.frequency === 'weekly' && (
                <TextField select size="small" label="Day" value={p.schedule.dayOfWeek} sx={{ width: 140 }} onChange={(e) => setSchedule({ dayOfWeek: Number(e.target.value) })}>
                  {DAYS.map((d, i) => <MenuItem key={d} value={i}>{d}</MenuItem>)}
                </TextField>
              )}
              {p.schedule.frequency === 'monthly' && (
                <TextField type="number" size="small" label="Day of the month" value={p.schedule.dayOfMonth} sx={{ width: 140 }} inputProps={{ min: 1, max: 31 }}
                  onChange={(e) => setSchedule({ dayOfMonth: Math.min(31, Math.max(1, Number(e.target.value))) })} />
              )}
              {p.schedule.frequency !== 'hourly' && (
                <TextField type="time" size="small" label="Time" value={p.schedule.time} sx={{ width: 140 }} onChange={(e) => e.target.value && setSchedule({ time: e.target.value })} />
              )}
            </Stack>
          )}
        </Section>

        <Section title="Leave out" help="A name such as *.iso or node_modules matches everywhere. A full path matches one place.">
          <FormControlLabel control={<Switch checked={p.useStandardExclusions} onChange={(e) => set({ useStandardExclusions: e.target.checked })} />} label="Caches, trash and system folders" />
          <PathList paths={p.excludePatterns} onRemove={(x) => set({ excludePatterns: p.excludePatterns.filter((s) => s !== x) })} />
          <Stack direction="row" spacing={1}>
            <TextField size="small" label="Name or path" value={pattern} onChange={(e) => setPattern(e.target.value)} onKeyDown={(e) => { if (e.key === 'Enter') addPattern(); }} />
            <Button variant="outlined" onClick={addPattern} disabled={!pattern.trim()}>Add</Button>
          </Stack>
        </Section>

        <Section title="Old backups" help="When the disk is full, the oldest backups are deleted first. The latest one is never deleted.">
          <FormControlLabel control={<Switch checked={p.retention.autoDelete} onChange={(e) => setRetention({ autoDelete: e.target.checked })} />} label="Delete old backups automatically" />
          {p.retention.autoDelete && (
            <Stack direction="row" spacing={2} useFlexGap flexWrap="wrap">
              {KEEP.map(({ key, label }) => (
                <TextField key={key} type="number" size="small" label={label} value={p.retention[key]} sx={{ width: 150 }} inputProps={{ min: 0 }}
                  onChange={(e) => setRetention({ [key]: Math.max(0, Math.floor(Number(e.target.value))) })} />
              ))}
            </Stack>
          )}
        </Section>

        <Section title="Storage">
          <TextField select size="small" label="Compression" value={p.compressionLevel} sx={{ width: 320 }} onChange={(e) => set({ compressionLevel: Number(e.target.value) })}>
            <MenuItem value={0}>None (files can be opened directly)</MenuItem>
            <MenuItem value={1}>Fast</MenuItem><MenuItem value={6}>Balanced</MenuItem><MenuItem value={9}>Smallest</MenuItem>
            {![0, 1, 6, 9].includes(p.compressionLevel) && <MenuItem value={p.compressionLevel}>Level {p.compressionLevel}</MenuItem>}
          </TextField>
          <FormControlLabel control={<Switch checked={p.verifyAfterBackup} onChange={(e) => set({ verifyAfterBackup: e.target.checked })} />} label="Read new files back to verify them" />
          <FormControlLabel control={<Switch checked={p.encryptionEnabled} onChange={(e) => set({ encryptionEnabled: e.target.checked })} />} label="Encrypt file contents" />
          {p.encryptionEnabled && (
            <>
              <Alert severity="warning">Without the passphrase the backups cannot be read by anyone, including you. File names are not encrypted.</Alert>
              <Stack direction="row" spacing={2}>
                <TextField type="password" size="small" label={p.hasPassphrase ? 'Passphrase (already set)' : 'Passphrase'} value={passphrase} onChange={(e) => setPassphrase(e.target.value)} />
                <TextField type="password" size="small" label="Repeat passphrase" value={repeat} onChange={(e) => setRepeat(e.target.value)} />
              </Stack>
            </>
          )}
        </Section>

        {error && <Alert severity="error" sx={{ mb: 2 }}>{error}</Alert>}
        <Stack direction="row" spacing={1} alignItems="center"
          sx={{ position: 'sticky', bottom: 0, zIndex: 1, py: 2, bgcolor: 'background.default', borderTop: 1, borderColor: 'divider' }}>
          <Button variant="contained" onClick={save} disabled={!!problem || saving}>{saving ? 'Saving' : 'Save'}</Button>
          <Button onClick={() => navigate(-1)}>Cancel</Button>
          <Typography variant="body2" color="text.secondary" sx={{ flex: 1 }}>{problem}</Typography>
          {p.id && <Button color="error" onClick={() => setConfirmDelete(true)}>Delete profile</Button>}
        </Stack>
      <Dialog open={confirmDelete} onClose={() => setConfirmDelete(false)}>
        <DialogTitle>Delete the profile {p.name}?</DialogTitle>
        <DialogContent>
          Automatic backups for it stop. The backups already made stay on the disk{p.encryptionEnabled ? ', but the saved passphrase is removed from this computer' : ''}.
        </DialogContent>
        <DialogActions>
          <Button onClick={() => setConfirmDelete(false)}>Cancel</Button>
          <Button color="error" onClick={remove}>Delete profile</Button>
        </DialogActions>
      </Dialog>
    </Page>
  );
}
