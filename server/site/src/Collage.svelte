<script lang="ts">
  import { Toggle } from "@ui-sdk/svelte/toggle"
  import { createTooltipController, Tooltip, TooltipContent, TooltipTrigger, type TooltipContentState } from "@ui-sdk/svelte/tooltip"
  import { artUrl, type Bird } from "./lib/api"
  import { layout, type Placed, type Tables } from "./lib/collage"
  import { ago, times } from "./lib/words"

  let { birds, now, onpick }: { birds: Bird[]; now: string; onpick: (sci: string) => void } = $props()

  let width = $state(0)
  let height = $state(0)
  let tables = $state<Tables | null>(null)
  let handReady = $state(false)
  let named = $state(localStorage.getItem("names") !== "off")

  const hint = createTooltipController<Bird>()
  const drawable = $derived(birds.filter((bird) => bird.art))
  const undrawn = $derived(birds.filter((bird) => !bird.art))

  Promise.all([fetch("/upstream/masks.json"), fetch("/upstream/dims.json")])
    .then(([masks, dims]) => Promise.all([masks.json(), dims.json()]))
    .then(([masks, dims]) => (tables = { masks, dims }))
  document.fonts.load("16px Hand").then(() => (handReady = true), () => (handReady = true))

  const ruler = document.createElement("canvas").getContext("2d")
  function measure(text: string, px: number) {
    if (!ruler) return text.length * px * 0.42
    ruler.font = `${px}px Hand`
    return ruler.measureText(text).width
  }

  const placed = $derived.by<Placed<Bird>[]>(() => {
    if (!tables || !handReady || !width || !height) return []
    return layout(drawable, tables, { width, height, day: now.slice(0, 10), measure: named ? measure : null })
  })

  $effect(() => localStorage.setItem("names", named ? "on" : "off"))
</script>

<section aria-label="Birds heard">
  <div class="plate" bind:clientWidth={width} bind:clientHeight={height}>
    {#each placed as tile (tile.bird.sci)}
      <TooltipTrigger
        controller={hint}
        payload={tile.bird}
        class="bird"
        aria-label={tile.bird.com}
        style="left:{tile.x}px;top:{tile.y}px;width:{tile.w}px;height:{tile.h}px"
        onclick={() => onpick(tile.bird.sci)}
      >
        <img src={artUrl(tile.bird.slug, tile.flying, tile.w > 300 ? 640 : 320)} srcset="{artUrl(tile.bird.slug, tile.flying, 640)} 2x" alt="" draggable="false" />
        {#if tile.label}
          <span class="hand" style="left:{tile.label.x}px;top:{tile.h}px;font-size:{tile.label.px}px">{tile.bird.com}</span>
        {/if}
      </TooltipTrigger>
    {/each}
    <Tooltip controller={hint} delay={250}>
      <TooltipContent sideOffset={6}>
        {#snippet children(state: TooltipContentState<Bird>)}
          {#if state.payload}
            <strong>{state.payload.com}</strong><br />
            Heard {times(state.payload.n)}, last {ago(state.payload.last, now)}
          {/if}
        {/snippet}
      </TooltipContent>
    </Tooltip>
    {#if !birds.length}
      <img class="nest" src="/upstream/nest.webp" alt="An empty nest" />
    {/if}
  </div>

  <footer>
    <Toggle bind:pressed={named} class="names">Names</Toggle>
    {#if undrawn.length}
      <p class="quiet">
        Also heard, not yet illustrated:
        {#each undrawn as bird, i (bird.sci)}
          <button class="plain" onclick={() => onpick(bird.sci)}>{bird.com}</button>{i < undrawn.length - 1 ? ", " : "."}
        {/each}
      </p>
    {/if}
  </footer>
</section>

<style>
  section { flex: 1; display: flex; flex-direction: column; min-height: 0; }
  .plate {
    position: relative;
    flex: 1;
    min-height: clamp(24rem, 62dvh, 60rem);
    margin: 1rem 0;
  }
  .plate :global(.bird) {
    position: absolute;
    padding: 0;
    border: 0;
    background: none;
    cursor: pointer;
    transition: scale 160ms ease-out;
  }
  .plate :global(.bird:hover),
  .plate :global(.bird:focus-visible) { scale: 1.05; z-index: 2; }
  .plate :global(.bird:focus-visible) { outline-offset: 4px; border-radius: 6px; }
  .plate :global(.bird img) {
    display: block;
    width: 100%;
    height: 100%;
    filter: drop-shadow(0 2px 3px rgb(0 0 0 / 0.22));
    pointer-events: none;
  }
  .hand {
    position: absolute;
    translate: -50% 0;
    font-family: var(--av-hand);
    line-height: 1.2;
    white-space: nowrap;
    color: var(--av-soft);
    pointer-events: none;
  }
  .nest { position: absolute; inset: 0; margin: auto; width: min(22rem, 60%); opacity: 0.9; }
  footer { display: flex; flex-wrap: wrap; align-items: baseline; gap: 0.75rem 1.25rem; }
  footer :global(.names) {
    border: 1px solid var(--av-line);
    border-radius: 999px;
    background: none;
    padding: 0.3rem 0.85rem;
    font-size: 0.9rem;
    color: var(--av-soft);
    cursor: pointer;
  }
  footer :global(.names[data-pressed]) { background: var(--av-ink); border-color: var(--av-ink); color: var(--av-paper); }
  footer p { font-size: 0.9rem; max-width: var(--av-measure); }
  .plain {
    border: 0;
    padding: 0;
    background: none;
    color: var(--av-indigo);
    text-decoration: underline;
    text-underline-offset: 0.18em;
    cursor: pointer;
  }
</style>
