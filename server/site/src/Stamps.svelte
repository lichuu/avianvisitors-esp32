<script lang="ts">
  import { artUrl, lifeList, type LifeList, type Listed } from "./lib/api"
  import { stamps } from "./lib/stamps"
  import { spelled } from "./lib/words"

  let { onpick }: { onpick: (sci: string) => void } = $props()

  let list = $state<LifeList | null>(null)
  let printed = $state<{ bird: Listed; html: string }[]>([])
  let failed = $state(false)
  let sheet = $state<HTMLElement>()

  Promise.all([lifeList(), stamps()]).then(
    ([reply, press]) => {
      list = reply
      // Newest first, so a new bird is the first stamp you see.
      printed = [...reply.species].reverse().map((bird) => ({
        bird,
        html: press.markup(
          { sci: bird.sci, com: bird.com, index: bird.number, count: bird.n, placeholder: !bird.art },
          bird.art ? artUrl(bird.slug) : "/upstream/nest-eggs.webp",
        ),
      }))
    },
    () => (failed = true),
  )

  // The stamp designs paint their image treatments onto canvases once they are in the page.
  $effect(() => {
    if (printed.length && sheet) {
      const root = sheet
      requestAnimationFrame(() => window.FX?.run(root))
      // Again once the plates have had time to load, as upstream does.
      const again = setTimeout(() => window.FX?.run(root), 600)
      return () => clearTimeout(again)
    }
  })
</script>

<div class="opening">
  <h1>{list ? `${spelled(list.species.length).replace(/^./, (c) => c.toUpperCase())} stamps in the album` : "The album"}</h1>
  <p class="quiet">One stamp for every bird the station has heard, numbered in the order they first turned up.</p>
</div>

{#if failed}
  <p class="quiet">The stamps didn't load. Reload the page to try again.</p>
{:else}
  <div class="atlas-grid" bind:this={sheet}>
    {#each printed as item (item.bird.sci)}
      <button aria-label="{item.bird.com}, number {item.bird.number}" onclick={() => onpick(item.bird.sci)}>
        <!-- eslint-disable-next-line svelte/no-at-html-tags -->
        {@html item.html}
      </button>
    {/each}
  </div>
{/if}

<style>
  .opening { margin: clamp(1.5rem, 5vh, 3.5rem) 0 2rem; max-width: 46rem; }
  h1 { font-size: clamp(2rem, 5.2vw, 4rem); letter-spacing: -0.01em; }
  .opening p { margin-top: 0.6rem; font-size: 1.1rem; }
  .atlas-grid {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 1.75rem;
  }
  button {
    border: 0;
    padding: 0;
    background: none;
    cursor: pointer;
    text-align: left;
    transition: translate 160ms ease-out;
  }
  button:hover { translate: 0 -3px; }
  button:focus-visible { outline-offset: 6px; }
</style>
