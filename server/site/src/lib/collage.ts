// The collage layout: each bird sized by how often it was heard, then nested
// against the others by silhouette. The sizing rules and the packer are
// adapted from AvianVisitors' frontend (apt.js: tuning, renderCollage,
// maskPack) by Teddy Warner, CC BY-NC-SA 4.0, so the site packs birds the way
// the frame does. Names are set level under each bird instead of on a curve.

export type MaskRecord = { w: number; h: number; bits: string }
export type Tables = { masks: Record<string, MaskRecord>; dims: Record<string, [number, number]> }

export type Subject = { sci: string; com: string; n: number; slug: string; flight: boolean }

export type Placed<T extends Subject> = {
  bird: T
  flying: boolean
  x: number
  y: number
  w: number
  h: number
  label: { x: number; y: number; px: number } | null
}

type Box = { dx0: number; dy0: number; dx1: number; dy1: number }
type Mask = { w: number; h: number; cells: [number, number][] }
type Tile<T extends Subject> = {
  bird: T
  flying: boolean
  mask: Mask
  ar: number
  score: number
  area: number
  fullW: number
  fullH: number
  x: number
  y: number
  labelPx: number
  labelBox: Box | null
}

const GRID = 4            // page pixels per occupancy cell
const PAD = 3             // cells of air around each bird
const LABEL_PAD = 1
const FLIGHT_CHANCE = 0.15
const LABEL_MIN = 10
const LABEL_MAX = 21
const OFF = -99999

const decoded = new WeakMap<MaskRecord, Mask>()

function mask(slug: string, tables: Tables): Mask | null {
  const record = tables.masks[slug]
  if (!record) return null
  const hit = decoded.get(record)
  if (hit) return hit
  const bytes = atob(record.bits)
  const cells: [number, number][] = []
  for (let y = 0; y < record.h; y++) {
    for (let x = 0; x < record.w; x++) {
      const i = y * record.w + x
      if ((bytes.charCodeAt(i >> 3) >> (7 - (i & 7))) & 1) cells.push([x, y])
    }
  }
  const made = { w: record.w, h: record.h, cells }
  decoded.set(record, made)
  return made
}

function tuning(count: number) {
  return {
    budget: count <= 4 ? 0.46 : count <= 12 ? 0.4 : count <= 24 ? 0.34 : 0.28,
    countExponent: 0.65,
    floor: count <= 8 ? 0.01 : count <= 20 ? 0.0075 : 0.0055,
    stretch: 2.1,
  }
}

// A bird keeps its pose for the day instead of rerolling on every layout.
export function flies(sci: string, day: string): boolean {
  let hash = 2166136261
  for (const char of sci + day) hash = Math.imul(hash ^ char.charCodeAt(0), 16777619)
  return ((hash >>> 0) % 1000) / 1000 < FLIGHT_CHANCE
}

function pack<T extends Subject>(tiles: Tile<T>[], W: number, H: number, xBias: number, yBias: number, pad: number) {
  const GW = Math.ceil(W / GRID) + 2
  const GH = Math.ceil(H / GRID) + 2
  const grid = new Uint8Array(GW * GH)
  const clampX = (v: number) => (v < 0 ? 0 : v >= GW ? GW - 1 : v)
  const clampY = (v: number) => (v < 0 ? 0 : v >= GH ? GH - 1 : v)

  function taken(x0: number, y0: number, x1: number, y1: number) {
    for (let gy = y0; gy <= y1; gy++) {
      const row = gy * GW
      for (let gx = x0; gx <= x1; gx++) if (grid[row + gx]) return true
    }
    return false
  }
  function fill(x0: number, y0: number, x1: number, y1: number, margin: number) {
    const top = clampY(y0 - margin), bottom = clampY(y1 + margin)
    const left = clampX(x0 - margin), right = clampX(x1 + margin)
    for (let gy = top; gy <= bottom; gy++) grid.fill(1, gy * GW + left, gy * GW + right + 1)
  }
  function each(tile: Tile<T>, tx: number, ty: number, visit: (x0: number, y0: number, x1: number, y1: number, label: boolean) => boolean | void) {
    const sx = tile.fullW / tile.mask.w, sy = tile.fullH / tile.mask.h
    for (const [cx, cy] of tile.mask.cells) {
      if (visit(clampX(((tx + cx * sx) / GRID) | 0), clampY(((ty + cy * sy) / GRID) | 0),
                clampX(((tx + (cx + 1) * sx) / GRID) | 0), clampY(((ty + (cy + 1) * sy) / GRID) | 0), false)) return true
    }
    const b = tile.labelBox
    if (b && visit(clampX(((tx + b.dx0) / GRID) | 0), clampY(((ty + b.dy0) / GRID) | 0),
                   clampX(((tx + b.dx1) / GRID) | 0), clampY(((ty + b.dy1) / GRID) | 0), true)) return true
    return false
  }
  const collides = (tile: Tile<T>, tx: number, ty: number) => each(tile, tx, ty, taken)
  const stamp = (tile: Tile<T>, tx: number, ty: number) =>
    each(tile, tx, ty, (x0, y0, x1, y1, label) => fill(x0, y0, x1, y1, label ? Math.min(pad, LABEL_PAD) : pad))
  function outside(tile: Tile<T>, tx: number, ty: number) {
    const b = tile.labelBox
    if (tx < 0 || ty < 0 || tx + tile.fullW > W || ty + tile.fullH > H) return true
    return !!b && (tx + b.dx0 < 0 || ty + b.dy0 < 0 || tx + b.dx1 > W || ty + b.dy1 > H)
  }

  const cx = W / 2, cy = H / 2
  tiles.sort((a, b) => b.fullW * b.fullH - a.fullW * a.fullH)
  const placed: Tile<T>[] = []
  let seed = 0x9e3779b9
  const random = () => (seed = (seed * 16807) % 2147483647) / 2147483647

  for (const tile of tiles) {
    if (!placed.length) {
      tile.x = cx - tile.fullW / 2
      tile.y = cy - tile.fullH / 2
      stamp(tile, tile.x, tile.y)
      placed.push(tile)
      continue
    }
    let massX = 0, massY = 0, mass = 0
    for (const p of placed) {
      if (p.x === OFF) continue
      const a = p.fullW * p.fullH
      massX += (p.x + p.fullW / 2) * a
      massY += (p.y + p.fullH / 2) * a
      mass += a
    }
    massX /= mass
    massY /= mass

    let best: { x: number; y: number } | null = null
    let bestCost = Infinity
    const step = Math.max(GRID, Math.min(tile.fullW, tile.fullH) * 0.05)
    const reach = Math.max(W, H)
    let ring = -1
    const phase = random() * Math.PI * 2
    for (let r = 0; r <= reach; r += step) {
      if (ring >= 0 && r > ring + step * 2) break
      const samples = Math.max(36, Math.floor(r / 1.6))
      for (let k = 0; k < samples; k++) {
        const theta = phase + (k / samples) * Math.PI * 2
        const px = cx + r * xBias * Math.cos(theta) - tile.fullW / 2
        const py = cy + r * yBias * Math.sin(theta) - tile.fullH / 2
        if (outside(tile, px, py) || collides(tile, px, py)) continue
        const cost = Math.hypot((px + tile.fullW / 2 - massX) / xBias, (py + tile.fullH / 2 - massY) / yBias) + random() * step * 0.5
        if (cost < bestCost) {
          bestCost = cost
          best = { x: px, y: py }
        }
      }
      if (best && ring < 0) ring = r
    }
    tile.x = best ? best.x : OFF
    tile.y = best ? best.y : OFF
    if (best) stamp(tile, best.x, best.y)
    placed.push(tile)
  }
  return placed
}

export type Options = {
  width: number
  height: number
  day: string
  // Width of a name at a font size, or null to leave names off.
  measure: ((text: string, px: number) => number) | null
}

export function layout<T extends Subject>(birds: T[], tables: Tables, options: Options): Placed<T>[] {
  const { width: W, height: H, measure } = options
  if (!birds.length || W < 40 || H < 40) return []
  const T = tuning(birds.length)
  const budget = W * H * T.budget
  const floor = W * H * T.floor

  const tiles: Tile<T>[] = []
  for (const bird of birds) {
    let flying = bird.flight && flies(bird.sci, options.day)
    let m = mask(flying ? `${bird.slug}-2` : bird.slug, tables)
    if (!m && flying) {
      flying = false
      m = mask(bird.slug, tables)
    }
    if (!m) continue
    const size = tables.dims[flying ? `${bird.slug}-2` : bird.slug]
    tiles.push({
      bird, flying, mask: m, ar: size ? size[0] / size[1] : 1.4,
      score: Math.pow(Math.max(1, bird.n || 1), T.countExponent),
      area: 0, fullW: 0, fullH: 0, x: OFF, y: OFF, labelPx: 0, labelBox: null,
    })
  }
  if (!tiles.length) return []

  const total = tiles.reduce((sum, t) => sum + t.score, 0)
  for (const t of tiles) t.area = Math.max(floor, (budget * t.score) / total)
  // The floor can push the sum past the budget; take the excess from the big birds.
  const sum = tiles.reduce((a, t) => a + t.area, 0)
  if (sum > budget) {
    const fixed = tiles.filter((t) => t.area <= floor + 1e-9).reduce((a, t) => a + t.area, 0)
    const shrink = sum > fixed ? Math.min(1, Math.max(0, budget - fixed) / (sum - fixed)) : 1
    for (const t of tiles) if (t.area > floor + 1e-9) t.area *= shrink
  }
  for (const t of tiles) {
    t.fullW = Math.sqrt(t.area * t.ar)
    t.fullH = t.fullW / t.ar
  }

  function name(tiles: Tile<T>[]) {
    for (const t of tiles) {
      t.labelBox = null
      t.labelPx = 0
      if (!measure) continue
      const px = Math.round(Math.min(LABEL_MAX, Math.max(LABEL_MIN, Math.sqrt(t.fullW * t.fullH) * 0.16)))
      const half = measure(t.bird.com, px) / 2 + 2
      t.labelPx = px
      t.labelBox = { dx0: t.fullW / 2 - half, dx1: t.fullW / 2 + half, dy0: t.fullH, dy1: t.fullH + px * 1.2 }
    }
  }
  function bounds(placed: Tile<T>[]) {
    let L = Infinity, R = -Infinity, top = Infinity, bottom = -Infinity
    for (const t of placed) {
      if (t.x === OFF) continue
      const b = t.labelBox
      L = Math.min(L, t.x + (b ? Math.min(0, b.dx0) : 0))
      R = Math.max(R, t.x + (b ? Math.max(t.fullW, b.dx1) : t.fullW))
      top = Math.min(top, t.y)
      bottom = Math.max(bottom, t.y + (b ? b.dy1 : t.fullH))
    }
    return { L, R, top, bottom }
  }

  const narrow = W <= 700
  const xBias = narrow ? 1 : T.stretch
  const yBias = narrow ? 1.7 : 1
  const pad = narrow ? PAD - 1 : PAD
  name(tiles)
  let placed = pack(tiles, W, H, xBias, yBias, pad)
  let b = bounds(placed)
  for (let pass = 0; pass < 10; pass++) {
    const missing = placed.some((t) => t.x === OFF)
    const overflow = b.L < 0 || b.top < 0 || b.R > W || b.bottom > H
    if (!missing && !overflow) break
    let scale = 0.93
    if (overflow) {
      scale = Math.min(scale, (W * 0.96) / Math.max(b.R - b.L, W * 0.96), (H * 0.94) / Math.max(b.bottom - b.top, H * 0.94))
    }
    for (const t of tiles) {
      t.fullW *= scale
      t.fullH *= scale
    }
    name(tiles)
    placed = pack(tiles, W, H, xBias, yBias, pad)
    b = bounds(placed)
  }
  const dx = W / 2 - (b.L + b.R) / 2
  const dy = H / 2 - (b.top + b.bottom) / 2

  return placed
    .filter((t) => t.x !== OFF)
    .map((t) => ({
      bird: t.bird, flying: t.flying, x: t.x + dx, y: t.y + dy, w: t.fullW, h: t.fullH,
      label: t.labelBox ? { x: t.fullW / 2, y: t.fullH + t.labelPx * 0.85, px: t.labelPx } : null,
    }))
}
