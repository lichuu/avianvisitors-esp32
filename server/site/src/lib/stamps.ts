// Upstream's stamp system (stamps.js and its batches, by Teddy Warner,
// CC BY-NC-SA 4.0), loaded as it ships from the pinned checkout. It prints a
// species as a postage stamp whose design is chosen by the bird's family.

type StampBird = { sci: string; com: string; index: number; count: number; placeholder: boolean }

declare global {
  interface Window {
    STAMPS?: { markup(bird: StampBird, art: string): string; familyOf(sci: string): string }
    FX?: { run(root: Element): void }
  }
}

const SHEETS = ["stamps.css", "stamp-batch-root.css", "stamp-batch-a.css", "stamp-batch-b.css", "stamp-batch-c.css"]
const SCRIPTS = ["stamps.js", "stamp-batch-root.js", "stamp-batch-a.js", "stamp-batch-b.js", "stamp-batch-c.js"]

let loading: Promise<NonNullable<Window["STAMPS"]>> | null = null

function script(name: string) {
  return new Promise<void>((resolve, reject) => {
    const tag = document.createElement("script")
    tag.src = `/upstream/${name}`
    tag.onload = () => resolve()
    tag.onerror = () => reject(new Error(`${name} did not load`))
    document.head.append(tag)
  })
}

export function stamps() {
  loading ??= (async () => {
    for (const name of SHEETS) {
      const link = document.createElement("link")
      link.rel = "stylesheet"
      link.href = `/upstream/${name}`
      document.head.append(link)
    }
    // The designs refer to SVG filters that upstream keeps in its page.
    const filters = await fetch("/api/stamp-filters").then((reply) => reply.text())
    document.body.insertAdjacentHTML("beforeend", filters)
    // The batches extend the first script's tables, so order matters.
    for (const name of SCRIPTS) await script(name)
    if (!window.STAMPS) throw new Error("the stamp designs did not load")
    return window.STAMPS
  })()
  loading.catch(() => (loading = null))
  return loading
}
