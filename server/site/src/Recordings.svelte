<script lang="ts">
  import { recordingUrl, type Recording } from "./lib/api"
  import { decode, paint } from "./lib/spectrogram"
  import { ago, clock, date } from "./lib/words"

  let { recordings, now }: { recordings: Recording[]; now: string } = $props()

  const FIRST = 8
  let shown = $state(FIRST)
  let playing = $state<number | null>(null)
  let progress = $state(0)
  let broken = $state<Record<number, boolean>>({})
  let drawn = $state<Record<number, boolean>>({})

  // Some stations upload clips recorded very quietly (peaks near -66 dB), so
  // a clip is played from its samples with the gain that brings it to a
  // normal level, instead of through an <audio> element as it arrived.
  let context: AudioContext | null = null
  let source: AudioBufferSourceNode | null = null
  let frame = 0

  function gainFor(buffer: AudioBuffer) {
    const samples = buffer.getChannelData(0)
    let peak = 0
    for (let i = 0; i < samples.length; i++) {
      const level = Math.abs(samples[i])
      if (level > peak) peak = level
    }
    return peak > 0 ? Math.min(4000, Math.max(1, 0.7 / peak)) : 1
  }

  function stop() {
    cancelAnimationFrame(frame)
    if (source) {
      source.onended = null
      source.stop()
      source = null
    }
    playing = null
  }
  $effect(() => () => {
    stop()
    context?.close()
  })

  async function toggle(item: Recording) {
    if (playing === item.id) return stop()
    stop()
    // Created inside the click, which is what lets a browser start sound.
    context ??= new AudioContext()
    await context.resume()
    playing = item.id
    progress = 0
    let buffer: AudioBuffer
    try {
      buffer = await decode(recordingUrl(item.file))
    } catch {
      broken[item.id] = true
      if (playing === item.id) playing = null
      return
    }
    if (playing !== item.id) return
    const volume = context.createGain()
    volume.gain.value = gainFor(buffer)
    volume.connect(context.destination)
    source = context.createBufferSource()
    source.buffer = buffer
    source.connect(volume)
    source.onended = () => stop()
    const began = context.currentTime
    source.start()
    const tick = () => {
      if (!context || playing !== item.id) return
      progress = Math.min(1, (context.currentTime - began) / buffer.duration)
      frame = requestAnimationFrame(tick)
    }
    tick()
  }

  // Draw once the row is on screen, so a long list doesn't fetch every clip.
  function spectrogram(canvas: HTMLCanvasElement, item: Recording) {
    const watcher = new IntersectionObserver((entries) => {
      if (!entries.some((entry) => entry.isIntersecting)) return
      watcher.disconnect()
      const ink = getComputedStyle(canvas).color.match(/\d+/g)?.slice(0, 3).map(Number) as [number, number, number] | undefined
      decode(recordingUrl(item.file)).then(
        (buffer) => {
          paint(canvas, buffer, ink ?? [24, 32, 28])
          drawn[item.id] = true
        },
        () => (broken[item.id] = true),
      )
    })
    watcher.observe(canvas)
    return { destroy: () => watcher.disconnect() }
  }
</script>

{#if recordings.length}
  <ul>
    {#each recordings.slice(0, shown) as item (item.id)}
      <li>
        <button
          class="play"
          aria-label="{playing === item.id ? 'Pause' : 'Play'} the recording from {date(item.day)} at {clock(item.time)}"
          aria-pressed={playing === item.id}
          disabled={broken[item.id]}
          onclick={() => toggle(item)}
        >
          <svg viewBox="0 0 12 12" width="12" height="12" aria-hidden="true">
            {#if playing === item.id}
              <rect x="2.5" y="2" width="2.5" height="8" fill="currentColor" /><rect x="7" y="2" width="2.5" height="8" fill="currentColor" />
            {:else}
              <path d="M3 1.5 10.5 6 3 10.5Z" fill="currentColor" />
            {/if}
          </svg>
        </button>
        <div class="strip" class:ready={drawn[item.id]}>
          <canvas use:spectrogram={item} aria-hidden="true"></canvas>
          {#if playing === item.id}
            <span class="head" style="left:{progress * 100}%"></span>
          {/if}
        </div>
        <p class="when">
          {broken[item.id] ? "This recording isn't available." : `${ago(`${item.day} ${item.time}`, now)}, ${clock(item.time)}`}
          <span class="quiet">{Math.round(item.confidence * 100)}% sure</span>
        </p>
      </li>
    {/each}
  </ul>
  {#if shown < recordings.length}
    <button class="more" onclick={() => (shown += 12)}>Show more recordings</button>
  {/if}
{:else}
  <p class="quiet">No recordings were kept for this bird.</p>
{/if}

<style>
  ul { list-style: none; margin: 0; padding: 0; }
  li {
    display: grid;
    grid-template-columns: auto 1fr;
    grid-template-areas: "play strip" ". when";
    gap: 0.25rem 0.75rem;
    align-items: center;
    padding: 0.6rem 0;
    border-bottom: 1px solid var(--av-line);
  }
  .play {
    grid-area: play;
    display: grid;
    place-items: center;
    width: 2.5rem;
    height: 2.5rem;
    border: 1px solid var(--av-line);
    border-radius: 50%;
    background: none;
    cursor: pointer;
  }
  .play[aria-pressed="true"] { background: var(--av-ink); border-color: var(--av-ink); color: var(--av-paper); }
  .play:disabled { opacity: 0.4; cursor: default; }
  .strip {
    grid-area: strip;
    position: relative;
    height: 3rem;
    border-radius: 4px;
    background: var(--av-sunk);
    overflow: hidden;
  }
  canvas {
    display: block;
    width: 100%;
    height: 100%;
    color: var(--av-ink);
    opacity: 0;
    transition: opacity 200ms;
  }
  .strip.ready canvas { opacity: 1; }
  .head { position: absolute; top: 0; bottom: 0; width: 2px; background: var(--av-indigo); }
  .when { grid-area: when; display: flex; justify-content: space-between; gap: 1rem; font-size: 0.9rem; }
  .more {
    margin-top: 0.75rem;
    border: 1px solid var(--av-line);
    border-radius: 999px;
    background: none;
    padding: 0.4rem 1rem;
    cursor: pointer;
  }
</style>
