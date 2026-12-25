import { app, BrowserWindow, dialog, ipcMain, Menu, nativeImage, Notification, shell, Tray } from 'electron';
import { ChildProcess, spawn } from 'child_process';
import * as fs from 'fs';
import * as os from 'os';
import * as path from 'path';
import type { FileItem, ProfileStatus, Progress, Result, Settings } from '../shared';

const ROUTES = ['/', '/browse', '/profiles', '/settings'];

/** utm-core: from UTM_CORE, the source tree when developing, or the installed package. */
function findCore(): string {
  const candidates = [
    process.env.UTM_CORE,
    app.isPackaged ? undefined : path.join(app.getAppPath(), '../../out/src/core/utm-core'),
    '/usr/bin/utm-core',
  ];
  return candidates.find((c): c is string => !!c && fs.existsSync(c)) ?? '';
}

let core = '';
let window: BrowserWindow | null = null;
let tray: Tray | null = null;
let quitting = false;
let restoring: ChildProcess | null = null;
let settings: Settings | null = null;

function runCore<T>(
  args: string[],
  options: { stdin?: string; onProgress?: (p: Progress) => void; onSpawn?: (c: ChildProcess) => void } = {},
): Promise<Result<T>> {
  return new Promise((resolve) => {
    const child = spawn(core, ['--json', ...args], { stdio: ['pipe', 'pipe', 'pipe'] });
    options.onSpawn?.(child);
    let buffer = '';
    let last = '';
    let stderr = '';
    const line = (text: string) => {
      if (text.startsWith('PROGRESS:')) options.onProgress?.(JSON.parse(text.slice(9)));
      else if (text) last = text;
    };
    child.stdout.setEncoding('utf8');
    child.stdout.on('data', (chunk: string) => {
      const lines = (buffer + chunk).split('\n');
      buffer = lines.pop() ?? '';
      lines.forEach(line);
    });
    child.stderr.setEncoding('utf8');
    child.stderr.on('data', (chunk: string) => { stderr = (stderr + chunk).slice(-2000); });
    child.stdin.on('error', () => undefined); // The command may exit without reading its input.
    child.stdin.end(options.stdin ?? '');
    child.on('error', (e) => resolve({ ok: false, error: `The backup engine could not be started: ${e.message}` }));
    child.on('close', () => {
      line(buffer);
      try {
        const data = JSON.parse(last);
        resolve(typeof data.error === 'string' ? { ok: false, error: data.error } : { ok: true, data });
      } catch {
        resolve({ ok: false, error: stderr.trim() || 'The backup engine stopped unexpectedly' });
      }
    });
  });
}

async function getStatus(): Promise<ProfileStatus[]> {
  const r = await runCore<{ profiles: ProfileStatus[] }>(['status']);
  return r.ok ? r.data.profiles : [];
}

function notify(title: string, body: string) {
  if (settings?.showNotifications && Notification.isSupported()) {
    const n = new Notification({ title, body });
    n.on('click', () => showWindow('/'));
    n.show();
  }
}

function startBackup(profileId: string) {
  // Detached: closing the app must not interrupt a backup. Progress is read through "status".
  const child = spawn(core, ['start-backup', '--profile-id', profileId], { detached: true, stdio: 'ignore' });
  child.on('error', (e) => notify('Backup failed', e.message));
  child.on('exit', async (code) => {
    void updateTray();
    if (code === 130) return; // Stopped by the user
    const p = (await getStatus()).find((s) => s.id === profileId);
    if (!p) return;
    if (code === 0) notify('Backup finished', p.name);
    else if (code === 3) notify('Backup finished with problems', `${p.name}: some files could not be read`);
    else notify('Backup failed', `${p.name}: ${p.lastError || 'see the log for details'}`);
  });
  child.unref();
}

function showWindow(route?: string) {
  if (!window) createWindow();
  window?.show();
  window?.focus();
  if (route) window?.webContents.send('navigate', route);
}

function createWindow() {
  window = new BrowserWindow({
    width: 1180,
    height: 780,
    minWidth: 820,
    minHeight: 600,
    show: false,
    title: 'Ubuntu Time Machine',
    backgroundColor: '#1F0515',
    icon: path.join(app.getAppPath(), 'assets/icons/utm-256x256.png'),
    webPreferences: { preload: path.join(__dirname, 'preload.js'), contextIsolation: true, sandbox: true },
  });
  window.setMenuBarVisibility(false);
  // The window shows local content only.
  window.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
  window.webContents.on('will-navigate', (e) => e.preventDefault());
  void window.loadFile(path.join(__dirname, 'index.html'));
  window.once('ready-to-show', () => {
    if (!settings?.startMinimized || !tray) window?.show();
  });
  window.on('close', (e) => {
    if (quitting || !settings?.closeToTray || !tray) return;
    e.preventDefault();
    window?.hide();
  });
  window.on('closed', () => { window = null; });
}

async function updateTray() {
  if (!tray) return;
  const status = await getStatus();
  const running = status.filter((s) => s.running);
  const last = Math.max(0, ...status.map((s) => s.lastSuccess));
  const headline = running.length
    ? `Backing up ${running[0].name}: ${Math.floor(running[0].progress?.percentComplete ?? 0)}%`
    : last ? `Latest backup: ${new Date(last * 1000).toLocaleString()}` : 'No backups yet';
  tray.setToolTip(`Ubuntu Time Machine\n${headline}`);
  tray.setContextMenu(Menu.buildFromTemplate([
    { label: headline, enabled: false },
    { type: 'separator' },
    running.length
      ? { label: 'Stop backing up', click: () => void runCore(['stop']).then(updateTray) }
      : { label: 'Back up now', enabled: status.length > 0, click: () => { status.forEach((s) => startBackup(s.id)); setTimeout(updateTray, 1000); } },
    { label: 'Browse backups', click: () => showWindow('/browse') },
    { type: 'separator' },
    { label: 'Open Ubuntu Time Machine', click: () => showWindow() },
    { label: 'Settings', click: () => showWindow('/settings') },
    { label: 'Quit', click: () => app.quit() },
  ]));
}

function createTray() {
  const icon = nativeImage.createFromPath(path.join(app.getAppPath(), 'assets/icons/utm-64x64.png'));
  if (icon.isEmpty()) return;
  tray = new Tray(icon.resize({ width: 22, height: 22 }));
  tray.on('click', () => showWindow());
  void updateTray();
  setInterval(updateTray, 15000);
}

async function loadSettings() {
  const r = await runCore<Settings>(['get-settings']);
  if (r.ok) settings = r.data;
}

/** The folder as it is on the computer now, in the same form as "browse-backup". */
async function listFolder(folder: string): Promise<{ exists: boolean; items: FileItem[] }> {
  let names: string[];
  try { names = await fs.promises.readdir(folder); } catch { return { exists: false, items: [] }; }
  const items = await Promise.all(names.map(async (name): Promise<FileItem | null> => {
    const full = path.join(folder, name);
    try {
      const s = await fs.promises.lstat(full);
      const type = s.isDirectory() ? 'directory' : s.isSymbolicLink() ? 'link' : s.isFile() ? 'file' : null;
      if (!type) return null; // Sockets and devices are not backed up.
      const target = type === 'link' ? await fs.promises.readlink(full) : '';
      return { name, path: full, type, size: type === 'file' ? s.size : 0, mtime: Math.floor(s.mtimeMs / 1000), target };
    } catch { return null; } // Deleted in the meantime
  }));
  return { exists: true, items: items.filter((i): i is FileItem => !!i) };
}

function setupIpc() {
  const strings = (v: unknown): string[] => {
    if (!Array.isArray(v) || !v.every((x) => typeof x === 'string')) throw new Error('Invalid arguments');
    return v;
  };
  ipcMain.handle('core', (_e, args: unknown, stdin: unknown) =>
    runCore(strings(args), { stdin: typeof stdin === 'string' ? stdin : undefined }));
  ipcMain.handle('start-backup', (_e, id: unknown) => {
    startBackup(String(id));
  });
  ipcMain.handle('restore', async (_e, args: unknown) => {
    if (restoring) return { ok: false, error: 'Another restore is running' };
    try {
      return await runCore(['start-restore', ...strings(args)], {
        onSpawn: (c) => { restoring = c; },
        onProgress: (p) => window?.webContents.send('restore-progress', p),
      });
    } finally {
      restoring = null;
    }
  });
  ipcMain.handle('cancel-restore', () => { restoring?.kill('SIGTERM'); });
  ipcMain.handle('select-folders', async (_e, multiple: unknown) => {
    const options: Electron.OpenDialogOptions = {
      properties: ['openDirectory', 'createDirectory', 'showHiddenFiles', ...(multiple ? ['multiSelections' as const] : [])],
    };
    const r = window ? await dialog.showOpenDialog(window, options) : await dialog.showOpenDialog(options);
    return r.canceled ? [] : r.filePaths;
  });
  ipcMain.handle('list-folder', (_e, folder: unknown) => listFolder(String(folder)));
  ipcMain.handle('open-logs', () => {
    const base = process.env.XDG_CONFIG_HOME || path.join(os.homedir(), '.config');
    return shell.openPath(path.join(base, 'ubuntu-time-machine/logs')).then(() => undefined);
  });
  ipcMain.handle('settings-changed', loadSettings);
}

/** "ubuntu-time-machine --route=/browse", used by the launcher's right-click menu. */
function routeFrom(argv: string[]): string | undefined {
  const route = argv.find((a) => a.startsWith('--route='))?.slice(8);
  return route && ROUTES.includes(route) ? route : undefined;
}

// Keep Electron's own files out of the folder utm-core uses.
app.setPath('userData', path.join(app.getPath('appData'), 'ubuntu-time-machine-gui'));

if (!app.requestSingleInstanceLock()) {
  app.quit();
} else {
  app.on('second-instance', (_e, argv) => showWindow(routeFrom(argv)));
  app.on('before-quit', () => { quitting = true; });
  app.on('window-all-closed', () => {
    if (!tray || !settings?.closeToTray) app.quit();
  });
  void app.whenReady().then(async () => {
    core = findCore();
    if (!core) {
      dialog.showErrorBox('Backup engine missing', 'utm-core was not found. Reinstall Ubuntu Time Machine, or build it first.');
      app.exit(1);
      return;
    }
    setupIpc();
    await loadSettings();
    createTray();
    createWindow();
    const route = routeFrom(process.argv);
    if (route) window?.webContents.once('did-finish-load', () => setTimeout(() => showWindow(route), 200));
  });
}
