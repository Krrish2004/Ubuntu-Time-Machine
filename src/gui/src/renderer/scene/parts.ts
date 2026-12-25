import {
  ACESFilmicToneMapping, Color, DirectionalLight, Group, HemisphereLight, Mesh, MeshStandardMaterial, PCFSoftShadowMap,
  PMREMGenerator, Scene, WebGLRenderer,
} from 'three';
import { GLTFLoader } from 'three/examples/jsm/loaders/GLTFLoader.js';
import { RoomEnvironment } from 'three/examples/jsm/environments/RoomEnvironment.js';
import modelUrl from '../../../assets/models/scene.glb';

export type PartName = 'plate' | 'face' | 'dial' | 'tick' | 'tick_major' | 'hand_hour' | 'hand_minute' | 'hub' | 'gate' | 'drive' | 'drive_led';
export type Parts = Record<PartName, Mesh>;

export const ORANGE = new Color('#E95420');
const LAST_PLATE = new Color('#260C1C');
const FIRST_PLATE = new Color('#6B2A4D');

let loading: Promise<Parts> | null = null;

/** The Sculta model (assets/models/scene.sculta). It is built into the script because file:// pages cannot fetch. */
export function loadParts(): Promise<Parts> {
  loading ??= (async () => {
    const bytes = Uint8Array.from(atob(modelUrl.slice(modelUrl.indexOf(',') + 1)), (c) => c.charCodeAt(0));
    const { scene } = await new GLTFLoader().parseAsync(bytes.buffer, '');
    const parts = {} as Parts;
    scene.traverse((o) => { if (o instanceof Mesh) parts[o.name as PartName] = o; });
    return parts;
  })();
  return loading;
}

/** A copy with its own material, so that each one can be coloured by itself. */
export function copy(part: Mesh): Mesh<Mesh['geometry'], MeshStandardMaterial> {
  const m = new Mesh(part.geometry, (part.material as MeshStandardMaterial).clone());
  m.castShadow = true;
  m.receiveShadow = true;
  return m;
}

export function createRenderer(canvas: HTMLCanvasElement): WebGLRenderer {
  const r = new WebGLRenderer({ canvas, antialias: true, alpha: true, powerPreference: 'low-power' });
  r.toneMapping = ACESFilmicToneMapping;
  r.toneMappingExposure = 1.25;
  r.shadowMap.enabled = true;
  r.shadowMap.type = PCFSoftShadowMap;
  r.setClearAlpha(0);
  return r;
}

export function light(scene: Scene, renderer: WebGLRenderer) {
  const pmrem = new PMREMGenerator(renderer);
  scene.environment = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
  scene.environmentIntensity = 0.45;
  pmrem.dispose();
  scene.add(new HemisphereLight('#FFD9E8', '#2C001E', 0.7));
  const key = new DirectionalLight('#FFF1E6', 3.2);
  key.position.set(-3.5, 5, 6);
  key.castShadow = true;
  key.shadow.mapSize.set(1024, 1024);
  key.shadow.radius = 6;
  key.shadow.bias = -0.0006;
  key.shadow.normalBias = 0.02;
  Object.assign(key.shadow.camera, { left: -3.5, right: 3.5, top: 3.5, bottom: -3.5, near: 1, far: 18 });
  scene.add(key);
  const rim = new DirectionalLight('#FF7A45', 1.6);
  rim.position.set(5, 1.5, -3);
  scene.add(rim);
}

export interface Clock {
  group: Group;
  plates: Mesh[];
  ticks: Mesh<Mesh['geometry'], MeshStandardMaterial>[];
  setTime(date: Date): void;
}

/** A clock on the front of a stack of backups, one plate for each, the oldest at the far end. */
export function buildClock(parts: Parts, behind: number, simple = false): Clock {
  const group = new Group();
  const plates: Mesh[] = [];
  const gap = Math.min(0.34, 1.5 / Math.max(1, behind)); // A long history stays in the picture
  for (let i = 0; i <= behind; i += 1) {
    const m = copy(i ? parts.plate : parts.face);
    m.material.color.copy(FIRST_PLATE).lerp(LAST_PLATE, behind ? i / Math.max(behind, 4) : 0);
    m.position.z = -gap * i;
    plates.push(m);
    group.add(m);
  }
  const front = plates[0];
  const hour = copy(parts.hand_hour);
  const minute = copy(parts.hand_minute);
  front.add(copy(parts.dial), hour, minute, copy(parts.hub));
  if (simple) { hour.scale.x = 2; minute.scale.x = 2.4; }
  const ticks: Clock['ticks'] = [];
  if (!simple) {
    for (let i = 0; i < 60; i += 1) {
      const t = copy(i % 5 ? parts.tick : parts.tick_major);
      t.castShadow = false;
      t.rotation.z = -i * Math.PI / 30;
      ticks.push(t);
      front.add(t);
    }
  }
  return {
    group, plates, ticks,
    setTime(d) {
      const minutes = d.getMinutes() + d.getSeconds() / 60;
      minute.rotation.z = -minutes * Math.PI / 30;
      hour.rotation.z = -((d.getHours() % 12) + minutes / 60) * Math.PI / 6;
    },
  };
}
