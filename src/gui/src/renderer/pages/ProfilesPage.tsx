import { useEffect, useState } from 'react';
import { useNavigate } from 'react-router-dom';
import { Alert, Box, Button, ButtonBase, LinearProgress, Typography } from '@mui/material';
import { ChevronRight } from '@mui/icons-material';
import { api, errorText } from '../api';
import { Page } from '../components';
import type { Profile } from '../../shared';
import drive from '../../../assets/drive.png';

const schedule = (p: Profile) => (p.schedule.enabled ? `Backs up ${p.schedule.frequency}` : 'Backs up only when you ask');

export default function ProfilesPage() {
  const navigate = useNavigate();
  const [profiles, setProfiles] = useState<Profile[] | null>(null);
  const [error, setError] = useState('');
  useEffect(() => { api.profiles().then(setProfiles, (e) => setError(errorText(e))); }, []);
  return (
    <Page title="Profiles" action={<Button variant="contained" onClick={() => navigate('/profiles/new')}>New profile</Button>}>
      {error && <Alert severity="error">{error}</Alert>}
      {!profiles && !error && <LinearProgress />}
      {profiles?.length === 0 && <Typography color="text.secondary">A profile says what to back up, where to, and how often.</Typography>}
      {profiles?.map((p) => (
        <ButtonBase key={p.id} onClick={() => navigate(`/profiles/${p.id}`)} sx={{
          width: '100%', textAlign: 'left', gap: 3, py: 2.5, px: 1, borderTop: 1, borderColor: 'divider', font: 'inherit',
          '&:hover': { bgcolor: 'action.hover' }, '&.Mui-focusVisible': { outline: '2px solid', outlineColor: 'primary.main' },
        }}>
          <Box component="img" src={drive} alt="" sx={{ width: 112 }} />
          <Box sx={{ flex: 1, minWidth: 0 }}>
            <Typography variant="h3">{p.name}</Typography>
            <Typography color="text.secondary" noWrap>{p.sourcePaths.join(', ')} to {p.destinationPath}</Typography>
            <Typography variant="body2" color="text.secondary">{schedule(p)}{p.encryptionEnabled ? ', encrypted' : ''}</Typography>
          </Box>
          <ChevronRight color="action" />
        </ButtonBase>
      ))}
    </Page>
  );
}
