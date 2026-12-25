import { useEffect } from 'react';
import { Box } from '@mui/material';
import { BufferAttribute, BufferGeometry, CanvasTexture, Color, Fog, Group, MathUtils, PerspectiveCamera, Points, PointsMaterial, Scene } from 'three';
import { copy, light, ORANGE, Parts } from './parts';
import { reducedMotion, useScene, View } from './canvas';

const GATES = 14;
const GAP = 3.2;
const SPACE = '#14040E';

interface TunnelView extends View { travel(to: number): void }

/** A soft round dot. Without it, dust close to the camera shows as squares. */
function dot(): CanvasTexture {
  const canvas = Object.assign(document.createElement('canvas'), { width: 32, height: 32 });
  const c = canvas.getContext('2d');
  if (c) {
    const g = c.createRadialGradient(16, 16, 0, 16, 16, 16);
    g.addColorStop(0, '#FFFFFFFF');
    g.addColorStop(1, '#FFFFFF00');
    c.fillStyle = g;
    c.fillRect(0, 0, 32, 32);
  }
  return new CanvasTexture(canvas);
}

function createView(parts: Parts, renderer: Parameters<typeof light>[1], wake: () => void): TunnelView {
  const scene = new Scene();
  light(scene, renderer);
  scene.fog = new Fog(SPACE, 5, GAP * GATES * 0.8);
  const camera = new PerspectiveCamera(50, 1, 0.1, 80);
  const gates = new Group();
  for (let i = 0; i < GATES; i += 1) {
    const g = copy(parts.gate);
    g.castShadow = false;
    g.material.color.set('#772953');
    g.material.emissive.copy(ORANGE).lerp(new Color('#772953'), 0.6);
    g.material.emissiveIntensity = 0.3;
    gates.add(g);
  }
  scene.add(gates);

  // Dust, so that movement can be seen between the gates. Always the same pattern.
  const length = GAP * GATES;
  const dust = new Float32Array(420 * 3);
  for (let i = 0; i < 420; i += 1) {
    const r = (n: number) => { const x = Math.sin(i * 127.1 + n * 311.7) * 43758.5453; return x - Math.floor(x); };
    dust.set([(r(1) - 0.5) * 18, (r(2) - 0.5) * 11, -r(3) * length], i * 3);
  }
  const points = new BufferGeometry();
  points.setAttribute('position', new BufferAttribute(dust, 3));
  const near = new Points(points, new PointsMaterial({ color: '#E9B7CF', size: 0.05, map: dot(), transparent: true, depthWrite: false, opacity: 0.85 }));
  const far = near.clone();
  scene.add(near, far);

  let position = 0;
  let goal = 0;
  let scale = 1;
  return {
    travel(to) {
      goal = to;
      // A long jump should feel long, not take long.
      position = MathUtils.clamp(position, goal - 8, goal + 8);
      wake();
    },
    resize(w, h) {
      camera.aspect = w / h;
      camera.updateProjectionMatrix();
      scale = camera.aspect * 2.95;
    },
    draw(dt) {
      position = reducedMotion() ? goal : MathUtils.lerp(position, goal, 1 - Math.exp(-5 * dt));
      if (Math.abs(position - goal) < 0.002) position = goal;
      const offset = MathUtils.euclideanModulo(position, 1) * GAP;
      gates.children.forEach((g, i) => {
        g.position.z = offset - i * GAP;
        g.scale.set(scale, 4.4, 1);
      });
      const drift = MathUtils.euclideanModulo(position * GAP, length);
      near.position.z = drift;
      far.position.z = drift - length;
      camera.position.set(0, 0.25, 3.6);
      renderer.render(scene, camera);
      return position !== goal;
    },
  };
}

/** The space behind the backup windows. "position" counts the steps back in time. */
export default function TunnelScene({ position }: { position: number }) {
  const { ref, view, ready, failed, attempt } = useScene<TunnelView>(createView);
  useEffect(() => { view.current?.travel(position); }, [position, ready]); // eslint-disable-line react-hooks/exhaustive-deps
  return (
    <Box aria-hidden sx={{ position: 'absolute', inset: 0, background: `radial-gradient(ellipse at 50% 42%, #5E1F45 0%, #2C0A1F 45%, ${SPACE} 100%)` }}>
      {!failed && <canvas key={attempt} ref={ref} style={{ width: '100%', height: '100%', display: 'block', opacity: ready ? 1 : 0 }} />}
    </Box>
  );
}
