import { describe, expect, it } from "vitest"
import { flies, layout, type Subject, type Tables } from "./collage"
import { ago, spelled, times } from "./words"

// A solid 8x8 silhouette: base64 of eight 0xFF bytes.
const solid = () => ({ w: 8, h: 8, bits: "//////////8=" })

function flock(count: number): { birds: Subject[]; tables: Tables } {
  const birds = Array.from({ length: count }, (_, i) => ({
    sci: `Genus species${i}`, com: `Bird ${i}`, n: (i + 1) * 7, slug: `bird-${i}`, flight: false,
  }))
  const tables: Tables = { masks: {}, dims: {} }
  for (const bird of birds) {
    tables.masks[bird.slug] = solid()
    tables.dims[bird.slug] = [400, 300]
  }
  return { birds, tables }
}

const options = { width: 1200, height: 700, day: "2026-11-28", measure: (text: string, px: number) => text.length * px * 0.45 }

describe("layout", () => {
  it("places every bird inside the plate, names included", () => {
    const { birds, tables } = flock(24)
    const placed = layout(birds, tables, options)
    expect(placed).toHaveLength(24)
    for (const tile of placed) {
      expect(tile.x).toBeGreaterThanOrEqual(-1)
      expect(tile.y).toBeGreaterThanOrEqual(-1)
      expect(tile.x + tile.w).toBeLessThanOrEqual(options.width + 1)
      expect(tile.y + tile.h + tile.label!.px * 1.2).toBeLessThanOrEqual(options.height + 1)
    }
  })

  it("keeps birds from overlapping", () => {
    const { birds, tables } = flock(12)
    const placed = layout(birds, tables, { ...options, measure: null })
    for (const a of placed) {
      for (const b of placed) {
        if (a === b) continue
        const apart = a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y
        expect(apart).toBe(true)
      }
    }
  })

  it("draws a louder bird larger", () => {
    const { birds, tables } = flock(6)
    const placed = layout(birds, tables, options)
    const area = (com: string) => {
      const tile = placed.find((t) => t.bird.com === com)!
      return tile.w * tile.h
    }
    expect(area("Bird 5")).toBeGreaterThan(area("Bird 0"))
  })

  it("is the same every time, and skips birds with no silhouette", () => {
    const { birds, tables } = flock(8)
    const first = layout(birds, tables, options)
    expect(layout(birds, tables, options)).toEqual(first)
    delete tables.masks["bird-3"]
    expect(layout(birds, tables, options)).toHaveLength(7)
  })

  it("keeps a bird's pose for the day", () => {
    expect(flies("Cyanocitta cristata", "2026-11-28")).toBe(flies("Cyanocitta cristata", "2026-11-28"))
  })
})

describe("words", () => {
  it("spells small counts", () => {
    expect([0, 1, 13, 21, 40, 99, 1200].map(spelled)).toEqual(["no", "one", "thirteen", "twenty-one", "forty", "ninety-nine", "1,200"])
    expect([1, 2, 251].map(times)).toEqual(["once", "twice", "251 times"])
  })
  it("says how long ago", () => {
    const now = "2026-11-28 12:00:00"
    expect(ago("2026-11-28 11:59:30", now)).toBe("just now")
    expect(ago("2026-11-28 11:15:00", now)).toBe("45 minutes ago")
    expect(ago("2026-11-28 01:00:00", now)).toBe("11 hours ago")
    expect(ago("2026-11-26 12:00:00", now)).toBe("2 days ago")
  })
})
