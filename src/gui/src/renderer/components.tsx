import { ReactNode } from 'react';
import { Box, Stack, Typography } from '@mui/material';

/** A page with a title and, at the right, its main action. */
export function Page({ title, action, children }: { title: string; action?: ReactNode; children: ReactNode }) {
  return (
    <Box sx={{ maxWidth: 1040, mx: 'auto', px: { xs: 3, md: 5 }, py: 5 }}>
      <Stack direction="row" justifyContent="space-between" alignItems="center" spacing={2} sx={{ mb: 3 }}>
        <Typography variant="h2" sx={{ overflowWrap: 'anywhere' }}>{title}</Typography>
        {action}
      </Stack>
      {children}
    </Box>
  );
}

/** What a group of settings is for at the left, the settings themselves at the right. */
export function Section({ title, help, children }: { title: string; help?: string; children: ReactNode }) {
  return (
    <Box component="section" sx={{ display: 'grid', gridTemplateColumns: { xs: '1fr', md: '280px minmax(0, 1fr)' }, columnGap: 6, rowGap: 2, py: 3.5, borderTop: 1, borderColor: 'divider' }}>
      <Box>
        <Typography variant="h3">{title}</Typography>
        {help && <Typography variant="body2" color="text.secondary" sx={{ mt: 0.5 }}>{help}</Typography>}
      </Box>
      <Stack spacing={2} alignItems="flex-start" sx={{ minWidth: 0 }}>{children}</Stack>
    </Box>
  );
}
