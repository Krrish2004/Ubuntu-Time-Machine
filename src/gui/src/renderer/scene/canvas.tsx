import { useEffect, useRef, useState } from 'react';
import type { WebGLRenderer } from 'three';
import { createRenderer, loadParts, Parts } from './parts';

/** Draws one picture and says whether another one is needed. */
export interface View { draw(seconds: number): boolean; resize(width: number, height: number): void; dispose?(): void }

export const reducedMotion = () => window.matchMedia('(prefers-reduced-motion: reduce)').matches;

/**
 * A canvas that draws only when something changed, so that an idle window uses no processor time.
 * "wake" asks for a new picture. "attempt" must be the key of the canvas. "failed" is true where 3D graphics are not available.
 */
export function useScene<V extends View>(create: (parts: Parts, renderer: WebGLRenderer, wake: () => void) => V) {
  const ref = useRef<HTMLCanvasElement>(null);
  const view = useRef<V | null>(null);
  const wake = useRef<() => void>(() => undefined);
  const [failed, setFailed] = useState(false);
  const [ready, setReady] = useState(false);
  const [attempt, setAttempt] = useState(0);

  useEffect(() => {
    const canvas = ref.current;
    if (!canvas) return undefined;
    let frame = 0;
    let gone = false;
    let last = 0;
    let renderer: WebGLRenderer | null = null;
    // Graphics drivers can drop everything, for example after standby. Start again once, on a new canvas.
    const lost = () => { setReady(false); if (attempt) setFailed(true); else setAttempt(1); };
    canvas.addEventListener('webglcontextlost', lost);
    const loop = (now: number) => {
      frame = 0;
      if (gone || !view.current) return;
      const seconds = Math.min(0.05, (now - (last || now)) / 1000);
      last = now;
      if (view.current.draw(seconds)) request(); else last = 0;
    };
    const request = () => { if (!frame && !gone) frame = requestAnimationFrame(loop); };
    wake.current = request;
    const size = new ResizeObserver(() => {
      const { clientWidth: w, clientHeight: h } = canvas;
      if (!renderer || !w || !h) return;
      renderer.setPixelRatio(Math.min(2, window.devicePixelRatio));
      renderer.setSize(w, h, false);
      view.current?.resize(w, h);
      request();
    });
    loadParts().then((parts) => {
      if (gone) return;
      renderer = createRenderer(canvas);
      view.current = create(parts, renderer, request);
      size.observe(canvas);
      setReady(true);
    }).catch(() => { if (!gone) setFailed(true); });
    return () => {
      gone = true;
      canvas.removeEventListener('webglcontextlost', lost);
      cancelAnimationFrame(frame);
      size.disconnect();
      view.current?.dispose?.();
      view.current = null;
      renderer?.dispose();
    };
  }, [attempt]); // eslint-disable-line react-hooks/exhaustive-deps
  return { ref, view, wake: () => wake.current(), failed, ready, attempt };
}
