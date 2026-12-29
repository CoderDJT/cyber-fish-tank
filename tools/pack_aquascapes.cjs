// Compile the upstream 640x480 JPEG byte arrays to native ST7789 scanlines.
const fs = require('node:fs')
const { execFileSync } = require('node:child_process')
const source = fs.readFileSync(process.argv[2], 'utf8')
const dither = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5]
for (const [id, name, exposure] of [[5118, 'rock_garden', 1.12], [5230, 'prism_driftwood', 1.20]]) {
  const hex = source.split('// IMG_' + id + '.JPG')[1].split('};')[0].match(/0x[\da-f]{2}/gi)
  const pixels = execFileSync(process.env.FFMPEG || 'ffmpeg', [
    '-loglevel', 'error', '-i', 'pipe:0', '-vf',
    'crop=480:480:80:0,scale=240:240:flags=lanczos,unsharp=3:3:0.25',
    '-pix_fmt', 'rgb24', '-f', 'rawvideo', 'pipe:1'
  ], { input: Buffer.from(hex.map(Number)) })
  if (pixels.length !== 240 * 240 * 3) throw Error('Unexpected image size')
  const out = Buffer.alloc(240 * 240 * 2)
  for (let i = 0; i < 240 * 240; i++) {
    // Lift midtones behind the prism while keeping true blacks and white gravel.
    const threshold = (dither[(i & 3) + 4 * (Math.floor(i / 240) & 3)] - 7.5) / 24
    function channel(c, max) {
      const x = pixels[3 * i + c] / 255
      return Math.round(max * x * (exposure - (exposure - 1) * x) + threshold)
    }
    out.writeUInt16BE((channel(0, 31) << 11) | (channel(1, 63) << 5) | channel(2, 31), 2 * i)
  }
  fs.writeFileSync('main/assets/' + name + '.rgb565', out)
}
