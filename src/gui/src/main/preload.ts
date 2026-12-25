import { contextBridge, ipcRenderer } from 'electron';
import type { DesktopApi, Progress } from '../shared';

function subscribe<T>(channel: string, callback: (value: T) => void): () => void {
  const listener = (_e: unknown, value: T) => callback(value);
  ipcRenderer.on(channel, listener);
  return () => { ipcRenderer.removeListener(channel, listener); };
}

const api: DesktopApi = {
  core: (args, stdin) => ipcRenderer.invoke('core', args, stdin),
  startBackup: (id) => ipcRenderer.invoke('start-backup', id),
  restore: (args) => ipcRenderer.invoke('restore', args),
  cancelRestore: () => ipcRenderer.invoke('cancel-restore'),
  onRestoreProgress: (cb) => subscribe<Progress>('restore-progress', cb),
  selectFolders: (multiple) => ipcRenderer.invoke('select-folders', multiple),
  listFolder: (folder) => ipcRenderer.invoke('list-folder', folder),
  openLogs: () => ipcRenderer.invoke('open-logs'),
  settingsChanged: () => ipcRenderer.invoke('settings-changed'),
  onNavigate: (cb) => subscribe<string>('navigate', cb),
};

contextBridge.exposeInMainWorld('desktop', api);
