import type { Backup, DesktopApi, FileItem, FileVersion, Profile, ProfileStatus, Settings } from '../shared';

declare global {
  interface Window { desktop: DesktopApi }
}

async function core<T>(args: string[], stdin?: string): Promise<T> {
  const r = await window.desktop.core<T>(args, stdin);
  if (!r.ok) throw new Error(r.error);
  return r.data;
}

export const api = {
  status: () => core<{ profiles: ProfileStatus[] }>(['status']).then((r) => r.profiles),
  profiles: () => core<{ profiles: Profile[] }>(['list-profiles']).then((r) => r.profiles),
  saveProfile: (p: Profile) =>
    core<{ profile: Profile }>(['save-profile', '--profile-data', '-'], JSON.stringify(p)).then((r) => r.profile),
  deleteProfile: (id: string) => core(['delete-profile', '--profile-id', id]),
  /** Passed on standard input: arguments are visible to every user of the computer. */
  setPassphrase: (id: string, passphrase: string) => core(['set-passphrase', '--profile-id', id], passphrase + '\n'),
  resetDestination: (id: string) => core(['reset-destination', '--profile-id', id]),
  stopBackup: (id: string) => core(['cancel-backup', '--profile-id', id]),
  backups: (id: string) => core<{ backups: Backup[] }>(['list-backups', '--profile-id', id]).then((r) => r.backups),
  browse: (backup: string, path: string) =>
    core<{ exists: boolean; items: FileItem[] }>(['browse-backup', '--backup-id', backup, '--path', path]),
  history: (id: string, path: string) =>
    core<{ versions: FileVersion[] }>(['file-history', '--profile-id', id, '--path', path]).then((r) => r.versions),
  verify: (backup: string) => core<{ files: number; damaged: string[] }>(['verify', '--backup-id', backup]),
  deleteBackup: (backup: string) => core(['delete-backup', '--backup-id', backup]),
  settings: () => core<Settings>(['get-settings']),
  saveSettings: async (s: Settings) => {
    const saved = await core<Settings>(['save-settings', '--settings-data', '-'], JSON.stringify(s));
    await window.desktop.settingsChanged();
    return saved;
  },
  service: (action: 'status' | 'enable' | 'disable') => core<{ active: boolean; enabled: boolean }>(['service', action]),
  systemInfo: () => core<{ os: string; hostname: string; coreVersion: string }>(['system-info']),
};

export const errorText = (e: unknown) => (e instanceof Error ? e.message : String(e));

export function formatSize(bytes = 0): string {
  const units = ['B', 'KB', 'MB', 'GB', 'TB', 'PB'];
  let i = 0;
  let n = bytes;
  while (n >= 1000 && i < units.length - 1) { n /= 1000; i += 1; }
  return `${n.toFixed(i && n < 100 ? 1 : 0)} ${units[i]}`;
}

export const formatDate = (seconds: number) =>
  seconds ? new Date(seconds * 1000).toLocaleString(undefined, { dateStyle: 'medium', timeStyle: 'short' }) : 'Never';

export function formatRelative(seconds: number): string {
  const diff = seconds - Date.now() / 1000;
  const abs = Math.abs(diff);
  if (abs < 45) return diff > 0 ? 'in a moment' : 'just now';
  const f = new Intl.RelativeTimeFormat(undefined, { numeric: 'auto' });
  if (abs < 3600) return f.format(Math.round(diff / 60), 'minute');
  if (abs < 86400) return f.format(Math.round(diff / 3600), 'hour');
  return f.format(Math.round(diff / 86400), 'day');
}
