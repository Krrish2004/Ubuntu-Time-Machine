import { Group, Mesh, OrthographicCamera, PerspectiveCamera, PlaneGeometry, Scene, ShadowMaterial } from 'three';
import { buildClock, copy, createRenderer, light, loadParts } from '../../src/renderer/scene/parts';
import { DEEP } from '../../src/renderer/theme';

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

/** Draws the banner of README.md: a clock on a stack of backups, standing on the disk. */
async function banner(width: number): Promise<string> {
  const height = Math.round(width * 0.35);
  const parts = await loadParts();
  const model = document.createElement('canvas');
  const renderer = createRenderer(model);
  renderer.setSize(height * 1.5, height, false);
  const scene = new Scene();
  light(scene, renderer);
  const world = new Group();
  world.rotation.set(0.1, -0.62, 0);
  scene.add(world);
  const clock = buildClock(parts, 5);
  clock.setTime(new Date(2000, 0, 1, 10, 9));
  const led = copy(parts.drive_led);
  led.material.emissiveIntensity = 1.6;
  const drive = new Group();
  drive.add(copy(parts.drive), led);
  drive.scale.setScalar(1.25);
  drive.position.set(0, -1.52, -0.45);
  const floor = new Mesh(new PlaneGeometry(30, 30), new ShadowMaterial({ opacity: 0.38 }));
  floor.rotation.x = -Math.PI / 2;
  floor.position.y = -1.7;
  floor.receiveShadow = true;
  world.add(clock.group, drive, floor);
  const camera = new PerspectiveCamera(26, 1.5, 0.1, 50);
  camera.position.set(0, 0.55, 8.1);
  camera.lookAt(0, -0.28, 0);
  renderer.render(scene, camera);

  const canvas = Object.assign(document.createElement('canvas'), { width, height });
  const c = canvas.getContext('2d')!;
  const u = width / 1600;
  c.beginPath();
  c.roundRect(0, 0, width, height, 28 * u);
  c.clip();
  c.fillStyle = DEEP;
  c.fillRect(0, 0, width, height);
  c.drawImage(model, width - height * 1.5, 0);
  c.fillStyle = '#F6EAF0';
  c.font = `500 ${84 * u}px Ubuntu, sans-serif`;
  c.fillText('Ubuntu', 96 * u, 220 * u);
  c.fillText('Time Machine', 96 * u, 312 * u);
  c.fillStyle = '#C6A9B9';
  c.font = `400 ${32 * u}px Ubuntu, sans-serif`;
  c.fillText('Automatic backups, and an easy way back.', 98 * u, 384 * u);
  return canvas.toDataURL('image/png');
}

Object.assign(window, { render, banner });
