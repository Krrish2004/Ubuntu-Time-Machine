/** Types shared by the main process and the window. They mirror the JSON of utm-core. */

export interface Profile {
  id: string;
  name: string;
  sourcePaths: string[];
  destinationPath: string;
  excludePatterns: string[];
  useStandardExclusions: boolean;
  compressionLevel: number;
  encryptionEnabled: boolean;
  verifyAfterBackup: boolean;
  schedule: {
    enabled: boolean;
    frequency: 'hourly' | 'daily' | 'weekly' | 'monthly';
    time: string;
    dayOfWeek: number;
    dayOfMonth: number;
  };
  retention: {
    autoDelete: boolean;
    keepHourly: number;
    keepDaily: number;
    keepWeekly: number;
    keepMonthly: number;
    keepYearly: number;
  };
  hasPassphrase?: boolean;
}

export interface Progress {
  phase: 'scanning' | 'copying' | 'verifying' | 'restoring';
  currentFile: string;
  processedFiles: number;
  totalFiles: number;
  processedBytes: number;
  totalBytes: number;
  percentComplete: number;
}

/** Times are seconds since 1970; 0 means never. */
export interface Backup {
  id: string;
  profileId: string;
  time: number;
  fileCount?: number;
  size?: number;
  copiedSize?: number;
  status?: 'success' | 'partial' | 'damaged';
  errorCount?: number;
}

export interface ProfileStatus {
  id: string;
  name: string;
  destinationPath: string;
  connected: boolean;
  message: string;
  running: boolean;
  progress: Progress | null;
  lastSuccess: number;
  lastAttempt: number;
  lastError: string;
  nextRun: number;
  scheduleEnabled: boolean;
  backupCount: number;
  latest: Backup | null;
  oldest?: number;
  totalSpace?: number;
  freeSpace?: number;
}

export interface FileItem {
  name: string;
  path: string;
  type: 'file' | 'directory' | 'link';
  size: number;
  mtime: number;
  target: string;
}

export interface FileVersion extends FileItem {
  backupId: string;
  backupTime: number;
}

export interface Settings {
  theme: 'system' | 'light' | 'dark';
  startMinimized: boolean;
  closeToTray: boolean;
  showNotifications: boolean;
  pauseOnBattery: boolean;
  minFreeSpaceMb: number;
  reminderDays: number;
}

export interface RestoreResult {
  status: 'success' | 'partial';
  restoredFiles: number;
  skippedFiles: number;
  errorCount: number;
  errors: string[];
}

export type Result<T> = { ok: true; data: T } | { ok: false; error: string };

export interface DesktopApi {
  core<T>(args: string[], stdin?: string): Promise<Result<T>>;
  /** Starts a backup that keeps running even if the app is closed. */
  startBackup(profileId: string): Promise<void>;
  restore(args: string[]): Promise<Result<RestoreResult>>;
  cancelRestore(): Promise<void>;
  onRestoreProgress(callback: (p: Progress) => void): () => void;
  selectFolders(multiple: boolean): Promise<string[]>;
  /** The folder on this computer now, not in a backup. */
  listFolder(path: string): Promise<{ exists: boolean; items: FileItem[] }>;
  openLogs(): Promise<void>;
  settingsChanged(): Promise<void>;
  onNavigate(callback: (route: string) => void): () => void;
}
