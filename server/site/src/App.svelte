<script lang="ts">
  import { SegmentedControl, SegmentedControlIndicator, SegmentedControlItem } from "@ui-sdk/svelte/segmented-control"
  import { Tabs, TabsList, TabsPanel, TabsTab } from "@ui-sdk/svelte/tabs"
  import { heard, type Heard } from "./lib/api"
  import { count, spelled, times, windowPhrase } from "./lib/words"
  import BirdDialog from "./BirdDialog.svelte"
  import Collage from "./Collage.svelte"
  import Numbers from "./Numbers.svelte"
  import Stamps from "./Stamps.svelte"

  const windows = [
    { hours: "1", label: "Hour" },
    { hours: "12", label: "12 hours" },
    { hours: "24", label: "Day" },
    { hours: "168", label: "Week" },
    { hours: "0", label: "All" },
  ]

  let view = $state("collage")
  let hours = $state("24")
  let data = $state<Heard | null>(null)
  let failed = $state("")
  let selected = $state<string | null>(readHash())

  function readHash() {
    const found = /^#bird=(.+)$/.exec(location.hash)
    return found ? decodeURIComponent(found[1]) : null
  }
  function pick(sci: string | null) {
    selected = sci
    history.replaceState(null, "", sci ? `#bird=${encodeURIComponent(sci)}` : location.pathname)
  }

  $effect(() => {
    const asked = Number(hours)
    let stale = false
    const load = () =>
      heard(asked).then(
        (reply) => {
          if (stale) return
          data = reply
          failed = ""
          document.title = reply.name
        },
        () => {
          if (!stale) failed = "The bird list didn't load. It will try again in a few minutes."
        },
      )
    load()
    const timer = setInterval(load, 5 * 60_000)
    return () => {
      stale = true
      clearInterval(timer)
    }
  })

  const birds = $derived(data?.species ?? [])
  const headline = $derived.by(() => {
    if (!data) return ""
    const n = birds.length
    const noun = n === 1 ? "bird" : "birds"
    return `${spelled(n).replace(/^./, (c) => c.toUpperCase())} ${noun} ${windowPhrase(data.hours)}`
  })
  const lead = $derived.by(() => {
    if (!data) return ""
    if (!birds.length) return "Nothing has called yet. The list fills in as the station hears birds."
    const top = birds[0]
    if (birds.length === 1) return `Only the ${top.com}, heard ${times(top.n)}.`
    return `The ${top.com} most of all, heard ${times(top.n)} out of ${count(data.detections)} calls.`
  })
</script>

<svelte:window onhashchange={() => (selected = readHash())} />

<Tabs bind:value={view} class="page">
  <header>
    <p class="name">{data?.name ?? "Avian Visitors"}</p>
    <TabsList aria-label="Pages">
      <TabsTab value="collage">Collage</TabsTab>
      <TabsTab value="numbers">Numbers</TabsTab>
      <TabsTab value="stamps">Stamps</TabsTab>
    </TabsList>
    <SegmentedControl aria-label="Time window" bind:value={hours} class="windows" disabled={view === "stamps"}>
      <SegmentedControlIndicator />
      {#each windows as option (option.hours)}
        <SegmentedControlItem value={option.hours}>{option.label}</SegmentedControlItem>
      {/each}
    </SegmentedControl>
  </header>

  <TabsPanel value="collage">
    <div class="opening">
      <h1>{headline || "Listening"}</h1>
      <p class="quiet">{failed || lead}</p>
    </div>
    {#if data}
      <Collage {birds} now={data.now} onpick={pick} />
    {/if}
  </TabsPanel>

  <TabsPanel value="numbers">
    <Numbers heard={data} onpick={pick} />
  </TabsPanel>

  <TabsPanel value="stamps">
    <Stamps onpick={pick} />
  </TabsPanel>
</Tabs>

<BirdDialog sci={selected} onclose={() => pick(null)} />

<style>
  :global(.page) {
    min-height: 100dvh;
    display: flex;
    flex-direction: column;
    padding: 1.25rem clamp(1rem, 4vw, 3rem) 2rem;
  }
  header {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 0.75rem 1.5rem;
  }
  .name {
    font-family: var(--av-display);
    font-size: 1.15rem;
    margin-right: auto;
  }
  :global(.windows[data-disabled]) { opacity: 0.4; }
  :global([data-slot="tabs-panel"]) { flex: 1; display: flex; flex-direction: column; min-height: 0; }
  .opening { margin-top: clamp(1.5rem, 5vh, 3.5rem); max-width: 46rem; }
  h1 { font-size: clamp(2rem, 5.2vw, 4rem); letter-spacing: -0.01em; }
  .opening p { margin-top: 0.6rem; font-size: 1.1rem; }
</style>
