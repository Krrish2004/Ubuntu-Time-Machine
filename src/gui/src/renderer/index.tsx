import { createContext, StrictMode, useContext, useEffect, useMemo, useState } from 'react';
import { createRoot } from 'react-dom/client';
import { HashRouter } from 'react-router-dom';
import { CssBaseline, ThemeProvider, useMediaQuery } from '@mui/material';
import App from './App';
import { api } from './api';
import { makeTheme } from './theme';
import type { Settings } from '../shared';
import './styles/global.css';

const ThemeSetting = createContext<(theme: Settings['theme']) => void>(() => undefined);
export const useSetTheme = () => useContext(ThemeSetting);

function Root() {
  const systemDark = useMediaQuery('(prefers-color-scheme: dark)');
  const [choice, setChoice] = useState<Settings['theme']>('system');
  useEffect(() => { api.settings().then((s) => setChoice(s.theme)).catch(() => undefined); }, []);
  const dark = choice === 'dark' || (choice === 'system' && systemDark);

  const theme = useMemo(() => makeTheme(dark), [dark]);

  return (
    <ThemeSetting.Provider value={setChoice}>
      <ThemeProvider theme={theme}>
        <CssBaseline enableColorScheme />
        <HashRouter><App /></HashRouter>
      </ThemeProvider>
    </ThemeSetting.Provider>
  );
}

createRoot(document.getElementById('root')!).render(<StrictMode><Root /></StrictMode>);
