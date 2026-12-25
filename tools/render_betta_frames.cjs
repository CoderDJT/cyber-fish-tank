const fs = require("node:fs");

// Render the photographed fish as two textured surfaces. The body has
// thickness; the tail and outer fins flex independently of its heading.
const textureWidth = 128;
const textureHeight = 96;
const frameWidth = 216;
const frameHeight = 168;
const screenX = 12;
const screenY = 36;
const fps = 30;
const frames = 300;
const period = frames / fps;
const samples = 2;
const rasterWidth = frameWidth * samples;
const rasterHeight = frameHeight * samples;
const tau = 2 * Math.PI;

const [input, output] = process.argv.slice(2);
if (!input || !output) throw new Error("Usage: node tools/render_betta_frames.cjs betta_portrait.rgba frames.rgb");
const rgba = fs.readFileSync(input);
if (rgba.length !== textureWidth * textureHeight * 4) throw new Error("Expected 128x96 RGBA");

const premultiplied = new Uint8Array(rgba.length);
for (let i = 0; i < rgba.length; i += 4) {
  for (let c = 0; c < 3; c++) premultiplied[i + c] = Math.round(rgba[i + c] * rgba[i + 3] / 255);
  premultiplied[i + 3] = rgba[i + 3];
}
const depth = new Float32Array(rasterWidth * rasterHeight);
const raster = new Uint8Array(rasterWidth * rasterHeight * 3);
const frame = Buffer.alloc(frameWidth * frameHeight * 3);
const columns = 41;
const rows = 31;

function smoothstep(value) {
  const t = Math.max(0, Math.min(1, value));
  return t * t * (3 - 2 * t);
}

function vertices(phase, side) {
  const heading = Math.atan2(-0.49 * Math.sin(phase), Math.cos(phase));
  const cosine = Math.cos(heading);
  const sine = Math.sin(heading);
  const roll = 0.11 * Math.sin(2 * phase + 0.4);
  const pitch = 0.07 * Math.cos(phase + 0.45);
  const centerX = 120 - screenX + 25 * Math.sin(phase);
  const centerY = 117 - screenY + 7 * Math.sin(phase + 0.57) + 3 * Math.cos(2 * phase);
  const stroke = 6 * phase + 0.36 * Math.sin(2 * phase);
  const strokeDepth = 0.78 + 0.22 * Math.cos(2 * phase - 0.55);
  const tailRootX = .41;
  const tailRootY = .43;
  const result = [];

  for (let r = 0; r < rows; r++) {
    const v = r / (rows - 1);
    for (let c = 0; c < columns; c++) {
      const u = c / (columns - 1);
      const spine = v - (.425 - .15 * (u - tailRootX));
      const body = Math.max(0, 1 - ((u - .70) / .29) ** 2 - (spine / .13) ** 2);
      const trunkBend = smoothstep((.94 - u) / .53) * 3.1 * Math.sin(stroke + 2 * u);

      // Bend the fan radially from the peduncle so all the rays stay joined.
      // The outer rim picks up the stroke after the root and relaxes into an arc.
      const aft = (tailRootX - u) / tailRootX;
      const rayY = v - tailRootY;
      const radius = Math.hypot(Math.max(0, aft), 2.1 * rayY);
      const caudal = smoothstep(radius) * smoothstep((tailRootX + .09 - u) / .23);
      const wave = stroke - 3.4 * radius + 2.2 * rayY;
      const bend = Math.sin(wave) * strokeDepth;
      const fold = Math.sin(wave - .85);
      const spread = 1 + caudal * (.11 + .095 * Math.cos(3 * phase - 1.4 * radius));
      const tailStretch = Math.max(0, aft) * caudal * 10;

      // Soften the long outer hems without pulling them into the caudal fan.
      const hem = (1 - caudal) * smoothstep((Math.abs(spine) - .10) / .27)
        * smoothstep((.91 - u) / .51);
      const hemWave = stroke - (1 - u) * 4.6 + 4 * spine;
      const x = (u - .51) * 144 - tailStretch + caudal * 6 * bend ** 2;
      const y = (v - .50) * 112 + rayY * 112 * (spread - 1)
        + caudal * 4.5 * fold + hem * 2.7 * Math.sin(hemWave - .8);
      const z = side * 10.1 * Math.sqrt(body) + trunkBend
        + caudal * (20 * bend + 2.8 * fold) + hem * 5 * Math.sin(hemWave);
      const pitchedY = y * Math.cos(pitch) + x * Math.sin(pitch);
      const pitchedX = x * Math.cos(pitch) - y * Math.sin(pitch);
      const localY = pitchedY * Math.cos(roll) - z * Math.sin(roll);
      const localZ = pitchedY * Math.sin(roll) + z * Math.cos(roll);
      const projectedZ = pitchedX * sine + localZ * cosine + 11 * Math.cos(phase);
      const perspective = 1 + projectedZ * .0020;
      result.push({
        x: (centerX + (pitchedX * cosine - localZ * sine) * perspective) * samples,
        y: (centerY + localY * perspective) * samples,
        z: projectedZ, u: u * (textureWidth - 1), v: v * (textureHeight - 1)
      });
    }
  }
  return result;
}

function rasterize(a, b, c, light) {
  const denominator = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
  if (Math.abs(denominator) < 1e-6) return;
  const inv = 1 / denominator;
  const x0 = Math.max(0, Math.floor(Math.min(a.x, b.x, c.x)));
  const x1 = Math.min(rasterWidth, Math.ceil(Math.max(a.x, b.x, c.x)));
  const y0 = Math.max(0, Math.floor(Math.min(a.y, b.y, c.y)));
  const y1 = Math.min(rasterHeight, Math.ceil(Math.max(a.y, b.y, c.y)));

  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const dx = x + .5 - c.x;
      const dy = y + .5 - c.y;
      const wa = ((b.y - c.y) * dx + (c.x - b.x) * dy) * inv;
      const wb = ((c.y - a.y) * dx + (a.x - c.x) * dy) * inv;
      const wc = 1 - wa - wb;
      if (wa < -1e-7 || wb < -1e-7 || wc < -1e-7) continue;
      const dest = y * rasterWidth + x;
      const z = a.z * wa + b.z * wb + c.z * wc;
      if (z <= depth[dest]) continue;

      const u = Math.max(0, Math.min(textureWidth - 1, a.u * wa + b.u * wb + c.u * wc));
      const v = Math.max(0, Math.min(textureHeight - 1, a.v * wa + b.v * wb + c.v * wc));
      const sx = Math.floor(u), sy = Math.floor(v);
      const du = u - sx, dv = v - sy;
      const i = (sy * textureWidth + sx) * 4;
      const right = sx < textureWidth - 1 ? 4 : 0;
      const below = sy < textureHeight - 1 ? textureWidth * 4 : 0;
      const w0 = (1 - du) * (1 - dv), w1 = du * (1 - dv);
      const w2 = (1 - du) * dv, w3 = du * dv;
      const sample = channel => premultiplied[i + channel] * w0
        + premultiplied[i + right + channel] * w1
        + premultiplied[i + below + channel] * w2
        + premultiplied[i + below + right + channel] * w3;
      if (sample(3) < 5) continue;
      depth[dest] = z;
      for (let channel = 0; channel < 3; channel++) {
        raster[dest * 3 + channel] = Math.min(255, Math.round(sample(channel) * light));
      }
    }
  }
}

function render(index) {
  const phase = tau * (index / fps) / period;
  depth.fill(-Infinity);
  raster.fill(0);
  const light = .95 + .09 * Math.abs(Math.cos(phase));
  for (const side of [-1, 1]) {
    const mesh = vertices(phase, side);
    for (let r = 0; r < rows - 1; r++) {
      for (let c = 0; c < columns - 1; c++) {
        const k = r * columns + c;
        rasterize(mesh[k], mesh[k + 1], mesh[k + columns], light);
        rasterize(mesh[k + 1], mesh[k + columns + 1], mesh[k + columns], light);
      }
    }
  }
  for (let y = 0; y < frameHeight; y++) {
    for (let x = 0; x < frameWidth; x++) {
      const top = (y * samples * rasterWidth + x * samples) * 3;
      const bottom = top + rasterWidth * 3;
      const dest = (y * frameWidth + x) * 3;
      for (let c = 0; c < 3; c++) {
        frame[dest + c] = (raster[top + c] + raster[top + c + 3]
          + raster[bottom + c] + raster[bottom + c + 3] + 2) >> 2;
      }
    }
  }
}

const fd = fs.openSync(output, "w");
try {
  for (let index = 0; index < frames; index++) {
    render(index);
    fs.writeSync(fd, frame);
  }
} finally {
  fs.closeSync(fd);
}
console.log(`${frames} frames at ${fps} fps, ${frameWidth}x${frameHeight} RGB`);
