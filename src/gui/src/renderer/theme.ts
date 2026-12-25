import { createTheme } from '@mui/material';

/** The deep aubergine that the hero, the navigation and the backup browser share in both appearances. */
export const DEEP = '#2C0A1F';
export const RAIL = '#1F0515';

export const makeTheme = (dark: boolean) => createTheme({
  palette: {
    mode: dark ? 'dark' : 'light',
    primary: { main: dark ? '#F47B52' : '#C7401A', contrastText: dark ? '#23050F' : '#FFFFFF' },
    secondary: { main: dark ? '#D08DB2' : '#772953' },
    success: { main: dark ? '#6CCB82' : '#0E8420' },
    error: { main: dark ? '#FF8A95' : '#C7162B' },
    text: dark ? { primary: '#F6EAF0', secondary: '#C6A9B9' } : { primary: '#2A0F1F', secondary: '#6B4F5F' },
    divider: dark ? 'rgba(246,234,240,.14)' : 'rgba(44,10,31,.14)',
    background: dark ? { default: '#1A0812', paper: '#2A1320' } : { default: '#FFFFFF', paper: '#FFFFFF' },
  },
  shape: { borderRadius: 10 },
  typography: {
    fontFamily: 'Ubuntu, "Noto Sans", Cantarell, sans-serif',
    h1: { fontSize: 'clamp(2rem, 3.6vw, 3.1rem)', fontWeight: 500, lineHeight: 1.08, letterSpacing: '-.02em', textWrap: 'balance' },
    h2: { fontSize: '2rem', fontWeight: 500, lineHeight: 1.15, letterSpacing: '-.015em' },
    h3: { fontSize: '1.125rem', fontWeight: 500, lineHeight: 1.35 },
    button: { textTransform: 'none', fontWeight: 500, fontSize: '.9375rem' },
  },
  components: {
    MuiCssBaseline: { styleOverrides: { body: { fontVariantNumeric: 'tabular-nums' } } },
    MuiButton: { defaultProps: { disableElevation: true }, styleOverrides: { root: { minHeight: 40, paddingInline: 18 } } },
    MuiPaper: { styleOverrides: { root: { backgroundImage: 'none' } } },
    MuiDialog: { styleOverrides: { paper: { borderRadius: 16 } } },
    MuiDialogActions: { styleOverrides: { root: { padding: '8px 20px 20px' } } },
    MuiTooltip: { defaultProps: { enterDelay: 500 } },
  },
});
