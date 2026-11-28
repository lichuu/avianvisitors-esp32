export type Bird = {
  sci: string
  com: string
  n: number
  best: number
  last: string
  slug: string
  art: boolean
  flight: boolean
}

export type Heard = { name: string; hours: number; now: string; detections: number; species: Bird[] }

export type Tally = { detections: number; species: number }

export type Summary = {
  name: string
  now: string
  hour: Tally
  day: Tally
  week: Tally
  all: Tally
  since: string | null
  daily: { day: string; detections: number; species: number }[]
  today_by_hour: number[]
  usual_by_hour: number[]
  this_hour: number
  newest: (Bird & { first: string })[]
}

export type Listed = Bird & { first: string; number: number }

export type LifeList = { name: string; now: string; species: Listed[] }

export type Recording = { id: number; day: string; time: string; confidence: number; file: string }

export type BirdPage = Listed & {
  now: string
  by_hour: number[]
  about: { text?: string; wikipedia?: string; ebird?: string }
  recordings: Recording[]
}

async function get<T>(path: string): Promise<T> {
  const reply = await fetch(path)
  if (!reply.ok) throw new Error(`${path} answered ${reply.status}`)
  return reply.json()
}

export const heard = (hours: number) => get<Heard>(`/api/birds?hours=${hours}`)
export const summary = () => get<Summary>("/api/summary")
export const lifeList = () => get<LifeList>("/api/lifelist")
export const birdPage = (sci: string) => get<BirdPage>(`/api/bird?sci=${encodeURIComponent(sci)}`)

// Without a width it is the full plate; the collage asks for a smaller copy.
export const artUrl = (slug: string, flight = false, width?: 320 | 640) =>
  `/art/${slug}${flight ? "-2" : ""}.png${width ? `?w=${width}` : ""}`
export const recordingUrl = (file: string) => `/api/recording?file=${encodeURIComponent(file)}`
