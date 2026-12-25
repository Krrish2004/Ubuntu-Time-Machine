import { Group, OrthographicCamera, Scene } from 'three';
import { buildClock, copy, createRenderer, light, loadParts } from '../../src/renderer/scene/parts';

/** Draws the app icon or the disk from the same model as the app. Called by main.js. */
async function render(what: 'icon' | 'small-icon' | 'drive', size: number): Promise<string> {
  const parts = await loadParts();
  const canvas = document.createElement('canvas');
  const renderer = createRenderer(canvas);
  const height = what === 'drive' ? Math.round(size * 0.6) : size;
  renderer.setSize(size, height, false);
  const scene = new Scene();
  light(scene, renderer);
  const world = new Group();
  scene.add(world);
  let half = 1.42;
  if (what === 'drive') {
    const led = copy(parts.drive_led);
    led.material.emissiveIntensity = 2;
    world.add(copy(parts.drive), led);
    world.rotation.set(0.62, -0.5, 0);
    half = 1.24;
  } else {
    const clock = buildClock(parts, what === 'icon' ? 3 : 1, what === 'small-icon');
    clock.setTime(new Date(2000, 0, 1, 10, 9));
    clock.group.position.z = 0.4;
    world.add(clock.group);
    world.rotation.set(0.2, -0.5, 0);
    if (what === 'small-icon') half = 1.18;
  }
  const h = half * height / size;
  const camera = new OrthographicCamera(-half, half, h, -h, 0.1, 30);
  camera.position.z = 10;
  renderer.render(scene, camera);
  return canvas.toDataURL('image/png');
}

Object.assign(window, { render });
