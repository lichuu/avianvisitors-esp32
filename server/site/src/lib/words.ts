const SMALL = ["no", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven",
  "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen"]
const TENS = ["", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"]

// Counts read as words up to ninety-nine, the way a field journal would put them.
export function spelled(n: number): string {
  if (n < 20) return SMALL[n]
  if (n < 100) return TENS[Math.floor(n / 10)] + (n % 10 ? "-" + SMALL[n % 10] : "")
  return n.toLocaleString("en-US")
}

export const count = (n: number) => n.toLocaleString("en-US")

export const times = (n: number) => (n === 1 ? "once" : n === 2 ? "twice" : `${count(n)} times`)

const WINDOW: Record<number, string> = {
  1: "in the last hour",
  12: "in the last twelve hours",
  24: "since this time yesterday",
  168: "this week",
  0: "so far",
}
export const windowPhrase = (hours: number) => WINDOW[hours] ?? ""

// Station times arrive as "YYYY-MM-DD HH:MM:SS" on the station's own clock.
const parse = (stamp: string) => new Date(stamp.replace(" ", "T"))

export function ago(stamp: string, now: string): string {
  const minutes = Math.max(0, Math.round((parse(now).getTime() - parse(stamp).getTime()) / 60000))
  if (minutes < 2) return "just now"
  if (minutes < 60) return `${minutes} minutes ago`
  const hours = Math.round(minutes / 60)
  if (hours < 24) return hours === 1 ? "an hour ago" : `${hours} hours ago`
  const days = Math.round(hours / 24)
  return days === 1 ? "yesterday" : `${days} days ago`
}

export const date = (stamp: string) =>
  parse(stamp.length === 10 ? stamp + " 12:00:00" : stamp).toLocaleDateString("en-US", { month: "long", day: "numeric" })

export const clock = (time: string) => {
  const [hour, minute] = time.split(":").map(Number)
  return `${hour % 12 || 12}:${String(minute).padStart(2, "0")} ${hour < 12 ? "am" : "pm"}`
}

export const hourName = (hour: number) => (hour === 0 ? "midnight" : hour === 12 ? "noon" : `${hour % 12} ${hour < 12 ? "am" : "pm"}`)
