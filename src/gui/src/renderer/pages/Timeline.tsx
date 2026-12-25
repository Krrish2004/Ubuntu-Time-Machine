import { KeyboardEvent, PointerEvent, useEffect, useMemo, useRef, useState } from 'react';
import { Box } from '@mui/material';
import { formatDate } from '../api';

const day = (t: number) => new Date(t * 1000).toDateString();
const dayLabel = (t: number) => {
  const d = new Date(t * 1000);
  const days = Math.round((new Date().setHours(0, 0, 0, 0) - new Date(t * 1000).setHours(0, 0, 0, 0)) / 864e5);
  if (days === 0) return 'Today';
  if (days === 1) return 'Yesterday';
  return d.toLocaleDateString(undefined, { day: 'numeric', month: 'short', ...(d.getFullYear() !== new Date().getFullYear() && { year: 'numeric' }) });
};

/** One mark for each backup, now at the bottom and the oldest at the top. "times" starts with the newest. */
export default function Timeline({ times, index, onChange }: { times: number[]; index: number; onChange: (index: number) => void }) {
  const ref = useRef<HTMLDivElement>(null);
  const [height, setHeight] = useState(0);
  const [hover, setHover] = useState<number | null>(null); // distance of the pointer from the bottom
  useEffect(() => {
    const observer = new ResizeObserver(([e]) => setHeight(e.contentRect.height));
    if (ref.current) observer.observe(ref.current);
    return () => observer.disconnect();
  }, []);

  const last = times.length; // position 0 is now, 1 the latest backup
  const gap = last ? Math.min(34, height / last) : 0;
  const nearest = (y: number) => Math.max(0, Math.min(last, Math.round(y / (gap || 1))));
  const fromBottom = (e: PointerEvent) => e.currentTarget.getBoundingClientRect().bottom - e.clientY;
  const name = (i: number) => (i ? formatDate(times[i - 1]) : 'Now');

  // A label for the newest backup of each day, where there is room for it.
  const labels = useMemo(() => {
    const out: { i: number; text: string }[] = [{ i: 0, text: 'Now' }];
    let previous = 0;
    times.forEach((t, k) => {
      const i = k + 1;
      if ((k === 0 || day(t) !== day(times[k - 1])) && (i - previous) * gap >= 24) { out.push({ i, text: dayLabel(t) }); previous = i; }
    });
    return out;
  }, [times, gap]);

  const key = (e: KeyboardEvent) => {
    const to = { ArrowUp: index + 1, ArrowDown: index - 1, PageUp: index + 10, PageDown: index - 10, Home: last, End: 0 }[e.key];
    if (to === undefined) return;
    e.preventDefault();
    onChange(Math.max(0, Math.min(last, to)));
  };
  const shown = hover === null ? null : nearest(hover);
  return (
    <Box ref={ref} role="slider" tabIndex={0} aria-label="Backup timeline" aria-orientation="vertical" aria-valuemin={0} aria-valuemax={last}
      aria-valuenow={index} aria-valuetext={name(index)} onKeyDown={key}
      onPointerDown={(e) => { e.currentTarget.setPointerCapture(e.pointerId); onChange(nearest(fromBottom(e))); }}
      onPointerMove={(e) => { const y = fromBottom(e); setHover(y); if (e.buttons & 1) onChange(nearest(y)); }}
      onPointerLeave={() => setHover(null)}
      sx={{ position: 'relative', height: '100%', width: '100%', cursor: 'pointer', touchAction: 'none', userSelect: 'none', borderRadius: '8px', '&:focus-visible': { outline: '2px solid #F47B52', outlineOffset: 12 } }}>
      {Array.from({ length: last + 1 }, (_, i) => {
        // Marks grow near the pointer, which makes close ones easy to tell apart.
        const swell = hover === null ? 0 : Math.max(0, 1 - Math.abs(hover - i * gap) / 70);
        const current = i === index;
        return <Box key={i} sx={{ position: 'absolute', right: 0, borderRadius: 1 }} style={{
          bottom: i * gap - (current ? 2 : 1), height: current ? 4 : 2, width: current ? 46 : 16 + 22 * swell * swell,
          background: current ? '#F47B52' : `rgba(246,234,240,${0.5 + 0.5 * swell})`,
        }} />;
      })}
      {labels.filter((l) => shown === null || Math.abs(l.i - shown) * gap >= 24).map((l) => (
        <Box key={l.i} sx={{ position: 'absolute', right: 58, fontSize: 13, lineHeight: '20px', whiteSpace: 'nowrap', color: l.i === index ? '#fff' : '#D9BFCD' }} style={{ bottom: l.i * gap - 10 }}>{l.text}</Box>
      ))}
      {shown !== null && (
        <Box sx={{ position: 'absolute', right: 54, px: 1, borderRadius: '6px', bgcolor: '#F6EAF0', color: '#2A0F1F', fontSize: 13, lineHeight: '26px', whiteSpace: 'nowrap', pointerEvents: 'none', zIndex: 1 }} style={{ bottom: shown * gap - 13 }}>{name(shown)}</Box>
      )}
    </Box>
  );
}
