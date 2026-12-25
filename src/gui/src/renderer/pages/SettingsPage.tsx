import { useEffect, useState } from 'react';
import { Alert, Button, FormControlLabel, LinearProgress, MenuItem, Stack, Switch, TextField } from '@mui/material';
import { api, errorText } from '../api';
import { Page, Section } from '../components';
import { useSetTheme } from '../index';
import type { Settings } from '../../shared';

type Toggle = 'startMinimized' | 'closeToTray' | 'showNotifications' | 'pauseOnBattery';

export default function SettingsPage() {
  const setTheme = useSetTheme();
  const [s, setS] = useState<Settings | null>(null);
  const [service, setService] = useState<{ active: boolean; enabled: boolean } | null>(null);
  const [about, setAbout] = useState('');
  const [error, setError] = useState('');
  useEffect(() => {
    api.settings().then(setS, (e) => setError(errorText(e)));
    api.service('status').then(setService, () => undefined);
    api.systemInfo().then((i) => setAbout(`Version ${i.coreVersion} on ${i.os}`), () => undefined);
  }, []);

  // Every change is saved at once, so there is no separate "save" step to forget.
  const change = async (c: Partial<Settings>) => {
    if (!s) return;
    const next = { ...s, ...c };
    setS(next);
    try { setS(await api.saveSettings(next)); setError(''); } catch (e) { setError(errorText(e)); }
    if (c.theme) setTheme(c.theme);
  };
  const toggleService = async (on: boolean) => {
    try { setService(await api.service(on ? 'enable' : 'disable')); setError(''); } catch (e) { setError(errorText(e)); }
  };
  if (!s) return error ? <Alert severity="error">{error}</Alert> : <LinearProgress />;
  const toggle = (key: Toggle, label: string) => (
    <FormControlLabel control={<Switch checked={s[key]} onChange={(e) => change({ [key]: e.target.checked })} />} label={label} />
  );
  const number = (key: 'minFreeSpaceMb' | 'reminderDays', label: string, help: string, factor = 1) => (
    <TextField key={`${key}${s[key]}`} type="number" size="small" label={label} helperText={help} defaultValue={s[key] / factor} inputProps={{ min: 0 }} sx={{ width: 340 }}
      onBlur={(e) => { const v = Math.max(0, Math.round(Number(e.target.value) * factor)); if (v !== s[key]) void change({ [key]: v }); }} />
  );

  return (
    <Page title="Settings">
      {error && <Alert severity="error" sx={{ mb: 2 }}>{error}</Alert>}
      <Section title="Automatic backups" help="Scheduled backups run in the background, also when this window is closed.">
        <FormControlLabel control={<Switch checked={!!service?.active} disabled={!service} onChange={(e) => toggleService(e.target.checked)} />} label="Run scheduled backups in the background" />
        {service && !service.active && <Alert severity="warning">Scheduled backups do not run while this is off.</Alert>}
        {toggle('pauseOnBattery', 'Wait while the computer runs on battery')}
        {number('reminderDays', 'Remind me after days without a backup', '0 turns the reminder off')}
      </Section>
      <Section title="Backup disk" help="Old backups are deleted to stay above this.">
        {number('minFreeSpaceMb', 'Always keep free on the backup disk, in GB', '', 1024)}
      </Section>
      <Section title="App">
        {toggle('showNotifications', 'Show notifications')}
        {toggle('closeToTray', 'Keep the icon in the top bar when the window is closed')}
        {toggle('startMinimized', 'Start without opening the window')}
        <TextField select size="small" label="Appearance" value={s.theme} onChange={(e) => change({ theme: e.target.value as Settings['theme'] })} sx={{ width: 220 }}>
          <MenuItem value="system">Same as system</MenuItem><MenuItem value="light">Light</MenuItem><MenuItem value="dark">Dark</MenuItem>
        </TextField>
      </Section>
      <Section title="About" help={about}>
        <Stack direction="row"><Button variant="outlined" onClick={() => void window.desktop.openLogs()}>Open log folder</Button></Stack>
      </Section>
    </Page>
  );
}
