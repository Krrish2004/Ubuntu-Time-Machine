import { PointerEvent, useEffect } from 'react';
import { Box } from '@mui/material';
import { Color, Group, MathUtils, Mesh, PerspectiveCamera, PlaneGeometry, Scene, ShadowMaterial } from 'three';
import { buildClock, copy, light, ORANGE, Parts } from './parts';
import { reducedMotion, useScene, View } from './canvas';
import fallback from '../../../assets/icons/utm-512x512.png';

interface State {
  /** Seconds since 1970 shown by the hands; 0 shows ten past ten. */
  time: number;
  backups: number;
  connected: boolean;
  running: boolean;
  /** 0 to 100, lights up the minute marks. */
  percent: number;
}

interface ClockView extends View { set(s: State): void; look(x: number, y: number): void }

const MARK = new Color('#F3E3EC');
const UNLIT = new Color('#5B3550');

function createView(parts: Parts, renderer: Parameters<typeof light>[1], wake: () => void): ClockView {
  const scene = new Scene();
  light(scene, renderer);
  const camera = new PerspectiveCamera(26, 1, 0.1, 50);
  const world = new Group();
  scene.add(world);

  const drive = new Group();
  const led = copy(parts.drive_led);
  drive.add(copy(parts.drive), led);
  drive.scale.setScalar(1.25);
  drive.position.set(0, -1.52, -0.45);
  world.add(drive);
  const floor = new Mesh(new PlaneGeometry(30, 30), new ShadowMaterial({ opacity: 0.38 }));
  floor.rotation.x = -Math.PI / 2;
  floor.position.y = -1.7;
  floor.receiveShadow = true;
  world.add(floor);

  let clock = buildClock(parts, 0);
  world.add(clock.group);
  let state: State | null = null;
  let phase = 0;
  let there = 1; // How far the disk is plugged in
  const aim = { x: 0, y: 0 };
  const now = { x: 0, y: 0 };

  return {
    set(s) {
      const behind = Math.min(7, Math.max(0, s.backups - 1));
      if (!state || clock.plates.length !== behind + 1) {
        world.remove(clock.group);
        clock = buildClock(parts, behind);
        world.add(clock.group);
      }
      if (!state) there = s.connected ? 1 : 0;
      state = s;
      clock.setTime(s.time ? new Date(s.time * 1000) : new Date(2000, 0, 1, 10, 9));
      const lit = Math.round(s.percent * 0.6);
      clock.ticks.forEach((t, i) => {
        const on = s.running && i < lit;
        t.material.color.copy(on ? ORANGE : s.running ? UNLIT : MARK);
        t.material.emissive.copy(ORANGE).multiplyScalar(on ? 0.7 : 0);
      });
      led.material.emissiveIntensity = s.connected ? 1.6 : 0;
      wake();
    },
    look(x, y) { aim.x = x; aim.y = y; wake(); },
    resize(w, h) {
      camera.aspect = w / h;
      // Keep the whole stack in view, however narrow the space is.
      const distance = 8.1 * Math.max(1, 1.02 / camera.aspect);
      camera.position.set(0, 0.55, distance);
      camera.lookAt(0, -0.28, 0);
      camera.updateProjectionMatrix();
    },
    draw(dt) {
      const still = reducedMotion();
      const ease = still ? 1 : 1 - Math.exp(-6 * dt);
      now.x = MathUtils.lerp(now.x, aim.x, ease);
      now.y = MathUtils.lerp(now.y, aim.y, ease);
      const wanted = state?.connected ? 1 : 0;
      there = MathUtils.lerp(there, wanted, ease);
      world.rotation.set(0.1 + now.y * 0.08, -0.62 + now.x * 0.16, 0);
      drive.position.x = (1 - there) * 5;
      drive.visible = there > 0.02;
      const waving = !!state?.running && !still;
      phase = waving ? phase + dt * 2.6 : 0;
      clock.plates.forEach((p, i) => { p.position.y = waving ? Math.sin(phase - i * 0.7) * 0.05 : 0; });
      renderer.render(scene, camera);
      return waving || Math.abs(now.x - aim.x) + Math.abs(now.y - aim.y) + Math.abs(there - wanted) > 0.002;
    },
  };
}

export default function ClockScene(props: State & { label: string }) {
  const { ref, view, failed, ready, attempt, wake } = useScene<ClockView>(createView);
  const { label, ...state } = props;
  useEffect(() => { view.current?.set(state); wake(); }, [ready, ...Object.values(state)]); // eslint-disable-line react-hooks/exhaustive-deps
  const look = (e: PointerEvent) => {
    const r = e.currentTarget.getBoundingClientRect();
    view.current?.look(((e.clientX - r.left) / r.width) * 2 - 1, ((e.clientY - r.top) / r.height) * 2 - 1);
  };
  if (failed) return <Box component="img" src={fallback} alt={label} sx={{ width: '100%', height: '100%', objectFit: 'contain' }} />;
  return (
    <Box component="canvas" key={attempt} ref={ref} role="img" aria-label={label} onPointerMove={look} onPointerLeave={() => view.current?.look(0, 0)}
      sx={{ width: '100%', height: '100%', display: 'block', opacity: ready ? 1 : 0, transition: 'opacity .4s' }} />
  );
}
