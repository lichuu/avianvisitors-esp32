// A recording's spectrogram, drawn from its samples: time left to right,
// pitch bottom to top, louder is more ink.

const SIZE = 512
const HOP = 256
const TOP_HZ = 11000   // most birdsong sits below this

const cache = new Map<string, Promise<AudioBuffer>>()

export function decode(url: string): Promise<AudioBuffer> {
  let pending = cache.get(url)
  if (!pending) {
    pending = fetch(url)
      .then((reply) => {
        if (!reply.ok) throw new Error(`recording answered ${reply.status}`)
        return reply.arrayBuffer()
      })
      .then((bytes) => new OfflineAudioContext(1, 1, 44100).decodeAudioData(bytes))
    pending.catch(() => cache.delete(url))
    cache.set(url, pending)
  }
  return pending
}

// In-place radix-2 FFT.
function fft(re: Float32Array, im: Float32Array) {
  const n = re.length
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1
    for (; j & bit; bit >>= 1) j ^= bit
    j ^= bit
    if (i < j) {
      ;[re[i], re[j]] = [re[j], re[i]]
      ;[im[i], im[j]] = [im[j], im[i]]
    }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const angle = (-2 * Math.PI) / len
    const stepRe = Math.cos(angle), stepIm = Math.sin(angle)
    for (let start = 0; start < n; start += len) {
      let wRe = 1, wIm = 0
      for (let k = 0; k < len / 2; k++) {
        const a = start + k, b = a + len / 2
        const tRe = re[b] * wRe - im[b] * wIm
        const tIm = re[b] * wIm + im[b] * wRe
        re[b] = re[a] - tRe
        im[b] = im[a] - tIm
        re[a] += tRe
        im[a] += tIm
        const next = wRe * stepRe - wIm * stepIm
        wIm = wRe * stepIm + wIm * stepRe
        wRe = next
      }
    }
  }
}

export function magnitudes(samples: Float32Array, sampleRate: number) {
  const bins = Math.min(SIZE / 2, Math.floor((TOP_HZ / sampleRate) * SIZE))
  const frames = Math.max(1, Math.floor((samples.length - SIZE) / HOP) + 1)
  const out = new Float32Array(frames * bins)
  const window = Float32Array.from({ length: SIZE }, (_, i) => 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / (SIZE - 1)))
  const re = new Float32Array(SIZE), im = new Float32Array(SIZE)
  for (let frame = 0; frame < frames; frame++) {
    for (let i = 0; i < SIZE; i++) {
      re[i] = (samples[frame * HOP + i] ?? 0) * window[i]
      im[i] = 0
    }
    fft(re, im)
    for (let bin = 0; bin < bins; bin++) {
      out[frame * bins + bin] = Math.log10(1e-6 + Math.hypot(re[bin], im[bin]))
    }
  }
  return { frames, bins, levels: out }
}

// Each pitch has its own steady noise (wind, traffic, the microphone). Taking
// that out of every row leaves the calls, which is what a reader wants to see.
function quietLevels(levels: Float32Array, frames: number, bins: number) {
  const column = new Float32Array(frames)
  const floors = new Float32Array(bins)
  for (let bin = 0; bin < bins; bin++) {
    for (let frame = 0; frame < frames; frame++) column[frame] = levels[frame * bins + bin]
    floors[bin] = column.slice().sort()[frames >> 1]
  }
  return floors
}

const LOW_BINS = 6      // below ~500 Hz is rumble
const RANGE = 1.6       // log10 units above the noise that reach full ink (32 dB)

export function paint(canvas: HTMLCanvasElement, audio: AudioBuffer, ink: [number, number, number]) {
  const { frames, bins, levels } = magnitudes(audio.getChannelData(0), audio.sampleRate)
  const floors = quietLevels(levels, frames, bins)
  canvas.width = frames
  canvas.height = bins
  const context = canvas.getContext("2d")
  if (!context) return
  const image = context.createImageData(frames, bins)
  for (let frame = 0; frame < frames; frame++) {
    for (let bin = LOW_BINS; bin < bins; bin++) {
      const above = levels[frame * bins + bin] - floors[bin] - 0.45
      const strength = Math.max(0, Math.min(1, above / RANGE))
      const at = ((bins - 1 - bin) * frames + frame) * 4
      image.data[at] = ink[0]
      image.data[at + 1] = ink[1]
      image.data[at + 2] = ink[2]
      image.data[at + 3] = Math.round(255 * Math.sqrt(strength))
    }
  }
  context.putImageData(image, 0, 0)
}
