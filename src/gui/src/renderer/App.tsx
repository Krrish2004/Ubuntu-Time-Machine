import { ReactNode, useEffect } from 'react';
import { Navigate, Route, Routes, useLocation, useNavigate } from 'react-router-dom';
import { Box, ButtonBase } from '@mui/material';
import { FolderOutlined, HistoryOutlined, SettingsOutlined, ShieldOutlined } from '@mui/icons-material';
import OverviewPage from './pages/OverviewPage';
import BrowsePage from './pages/BrowsePage';
import ProfilesPage from './pages/ProfilesPage';
import ProfileEditor from './pages/ProfileEditor';
import SettingsPage from './pages/SettingsPage';
import { RAIL } from './theme';

const NAV: { text: string; path: string; icon: ReactNode }[] = [
  { text: 'Overview', path: '/', icon: <ShieldOutlined /> },
  { text: 'Browse', path: '/browse', icon: <HistoryOutlined /> },
  { text: 'Profiles', path: '/profiles', icon: <FolderOutlined /> },
  { text: 'Settings', path: '/settings', icon: <SettingsOutlined /> },
];

function Rail() {
  const navigate = useNavigate();
  const { pathname } = useLocation();
  return (
    <Box component="nav" aria-label="Main" sx={{ width: 92, flexShrink: 0, bgcolor: RAIL, color: '#F6EAF0', display: 'flex', flexDirection: 'column', gap: 1, p: 1.25, pt: 2 }}>
      {NAV.map((n) => {
        const selected = n.path === '/' ? pathname === '/' : pathname.startsWith(n.path);
        return (
          <ButtonBase key={n.path} aria-current={selected ? 'page' : undefined} onClick={() => navigate(n.path)}
            sx={{
              flexDirection: 'column', gap: 0.5, py: 1.25, borderRadius: '14px', font: 'inherit', fontSize: 13,
              color: selected ? '#fff' : '#C6A9B9', bgcolor: selected ? '#5E1F45' : 'transparent', transition: 'background-color .15s, color .15s',
              '&:hover': { bgcolor: selected ? '#5E1F45' : 'rgba(255,255,255,.07)', color: '#fff' },
              '&.Mui-focusVisible': { outline: '2px solid #F47B52', outlineOffset: -2 },
            }}>
            {n.icon}{n.text}
          </ButtonBase>
        );
      })}
    </Box>
  );
}

export default function App() {
  const navigate = useNavigate();
  const { pathname } = useLocation();
  useEffect(() => window.desktop.onNavigate((route) => navigate(route)), [navigate]);

  // Going back in time fills the whole window.
  if (pathname === '/browse') return <BrowsePage />;
  return (
    <Box sx={{ display: 'flex', height: '100%' }}>
      <Rail />
      <Box component="main" key={pathname} sx={{ flex: 1, minWidth: 0, overflow: 'auto' }}>
        <Routes>
          <Route path="/" element={<OverviewPage />} />
          <Route path="/profiles" element={<ProfilesPage />} />
          <Route path="/profiles/:id" element={<ProfileEditor />} />
          <Route path="/settings" element={<SettingsPage />} />
          <Route path="*" element={<Navigate to="/" replace />} />
        </Routes>
      </Box>
    </Box>
  );
}
