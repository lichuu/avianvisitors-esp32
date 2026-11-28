<script lang="ts">
  import { Dialog, DialogBackdrop, DialogClose, DialogContent, DialogDescription, DialogTitle } from "@ui-sdk/svelte/dialog"
  import { Toggle } from "@ui-sdk/svelte/toggle"
  import { artUrl, birdPage, type BirdPage } from "./lib/api"
  import { ago, date, hourName, times } from "./lib/words"
  import Recordings from "./Recordings.svelte"

  let { sci, onclose }: { sci: string | null; onclose: () => void } = $props()

  let bird = $state<BirdPage | null>(null)
  let failed = $state(false)
  let flying = $state(false)

  $effect(() => {
    const asked = sci
    bird = null
    failed = false
    flying = false
    if (!asked) return
    birdPage(asked).then(
      (reply) => {
        if (sci === asked) bird = reply
      },
      () => {
        if (sci === asked) failed = true
      },
    )
  })

  const busiest = $derived(bird ? bird.by_hour.indexOf(Math.max(...bird.by_hour)) : 0)
  const hourPeak = $derived(bird ? Math.max(1, ...bird.by_hour) : 1)
</script>

<Dialog open={sci !== null} onOpenChange={(open) => !open && onclose()}>
  <DialogBackdrop class="veil" />
  <DialogContent class="card">
    <DialogClose class="close" aria-label="Close">
      <svg viewBox="0 0 16 16" width="16" height="16" aria-hidden="true"><path d="M3 3l10 10M13 3L3 13" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" /></svg>
    </DialogClose>
    {#if bird}
      <div class="plate">
        {#if bird.art}
          <img src={artUrl(bird.slug, flying && bird.flight)} alt="Illustration of a {bird.com}" />
          {#if bird.flight}
            <Toggle bind:pressed={flying} class="pose">In flight</Toggle>
          {/if}
        {:else}
          <img src="/upstream/nest-eggs.webp" alt="" />
          <p class="quiet">No illustration of this bird yet.</p>
        {/if}
      </div>
      <div class="facts">
        <p class="quiet number">Number {bird.number} in the album</p>
        <DialogTitle class="title">{bird.com}</DialogTitle>
        <p class="sci">{bird.sci}</p>
        <DialogDescription class="heard">
          Heard {times(bird.n)}. First on {date(bird.first)}, last {ago(bird.last, bird.now)}.
          Most often around {hourName(busiest)}.
        </DialogDescription>

        <div class="hours" role="img" aria-label="Calls by hour of day, busiest around {hourName(busiest)}">
          {#each bird.by_hour as value, hour (hour)}
            <span style="height:{Math.max(4, (value / hourPeak) * 100)}%" class:none={!value}></span>
          {/each}
        </div>
        <p class="quiet scale"><span>midnight</span><span>noon</span><span>midnight</span></p>

        {#if bird.about.text}
          <p class="about">{bird.about.text}</p>
        {/if}
        <p class="links">
          {#if bird.about.wikipedia}<a href={bird.about.wikipedia} target="_blank" rel="noopener">Wikipedia</a>{/if}
          {#if bird.about.ebird}<a href={bird.about.ebird} target="_blank" rel="noopener">eBird</a>{/if}
        </p>

        <h3>Recordings</h3>
        {#key bird.sci}
          <Recordings recordings={bird.recordings} now={bird.now} />
        {/key}
      </div>
    {:else}
      <div class="facts">
        <DialogTitle class="title">{failed ? "This bird didn't load" : "Fetching"}</DialogTitle>
        <DialogDescription class="heard">
          {failed ? "Close this and try the bird again." : "One moment."}
        </DialogDescription>
      </div>
    {/if}
  </DialogContent>
</Dialog>

<style>
  :global(.veil) {
    position: fixed;
    inset: 0;
    background: color-mix(in srgb, var(--av-sunk) 78%, transparent);
    backdrop-filter: blur(3px);
    transition: opacity 180ms;
  }
  :global(.veil[data-starting-style]),
  :global(.veil[data-ending-style]) { opacity: 0; }
  :global(.card) {
    position: fixed;
    inset: 0;
    margin: auto;
    width: min(60rem, calc(100vw - 2rem));
    height: fit-content;
    max-height: calc(100dvh - 2rem);
    overflow-y: auto;
    display: grid;
    grid-template-columns: minmax(0, 5fr) minmax(0, 6fr);
    border: 1px solid var(--av-line);
    border-radius: 14px;
    padding: 0;
    background: var(--av-raised);
    color: var(--av-ink);
    box-shadow: 0 24px 60px rgb(0 0 0 / 0.3);
    transition: opacity 180ms, translate 180ms;
  }
  :global(.card[data-starting-style]),
  :global(.card[data-ending-style]) { opacity: 0; translate: 0 10px; }
  :global(.card::backdrop) { background: none; }
  :global(.card .close) {
    position: absolute;
    top: 0.75rem;
    right: 0.75rem;
    z-index: 1;
    display: grid;
    place-items: center;
    width: 2.25rem;
    height: 2.25rem;
    border: 0;
    border-radius: 50%;
    background: var(--av-sunk);
    color: var(--av-ink);
    cursor: pointer;
  }
  .plate {
    position: sticky;
    top: 0;
    align-self: start;
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 1rem;
    padding: 2.5rem 1.5rem;
  }
  .plate img { width: 100%; max-height: 22rem; object-fit: contain; filter: drop-shadow(0 4px 6px rgb(0 0 0 / 0.25)); }
  .plate :global(.pose) {
    border: 1px solid var(--av-line);
    border-radius: 999px;
    background: none;
    padding: 0.3rem 0.85rem;
    font-size: 0.9rem;
    cursor: pointer;
  }
  .plate :global(.pose[data-pressed]) { background: var(--av-ink); border-color: var(--av-ink); color: var(--av-paper); }
  .facts { padding: 2.5rem 2.5rem 2rem 1rem; min-width: 0; }
  .number { font-size: 0.9rem; }
  .facts :global(.title) { font-size: clamp(2rem, 4vw, 2.9rem); margin: 0.15rem 0 0; }
  .sci { font-style: italic; color: var(--av-soft); }
  .facts :global(.heard) { margin: 1rem 0 1.25rem; max-width: var(--av-measure); }
  .hours { display: flex; align-items: flex-end; gap: 2px; height: 3.5rem; }
  .hours span { flex: 1; background: var(--av-ink); border-radius: 1px; }
  .hours span.none { background: var(--av-line); }
  .scale { display: flex; justify-content: space-between; font-size: 0.8rem; margin-top: 0.25rem; }
  .about { margin-top: 1.5rem; max-width: var(--av-measure); line-height: 1.6; }
  .links { display: flex; gap: 1.25rem; margin-top: 0.75rem; }
  h3 { font-size: 1.35rem; margin: 2rem 0 0.5rem; }

  @media (max-width: 720px) {
    :global(.card) { grid-template-columns: 1fr; }
    .plate { position: static; padding: 2.5rem 1.5rem 0; }
    .plate img { max-height: 14rem; }
    .facts { padding: 1.25rem 1.25rem 1.5rem; }
  }
</style>
