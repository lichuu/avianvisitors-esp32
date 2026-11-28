<script lang="ts">
  import { summary, type Heard, type Summary } from "./lib/api"
  import { count, date, hourName, windowPhrase } from "./lib/words"

  let { heard, onpick }: { heard: Heard | null; onpick: (sci: string) => void } = $props()

  let data = $state<Summary | null>(null)
  let failed = $state(false)
  summary().then((reply) => (data = reply), () => (failed = true))

  const periods = $derived(
    data
      ? [
          { label: "Last hour", tally: data.hour },
          { label: "Last 24 hours", tally: data.day },
          { label: "Last 7 days", tally: data.week },
          { label: data.since ? `Since ${date(data.since)}` : "All kept", tally: data.all },
        ]
      : [],
  )
  const top = $derived((heard?.species ?? []).slice(0, 8))
  const topMost = $derived(Math.max(1, ...top.map((bird) => bird.n)))

  // Hour chart geometry, in viewBox units.
  const W = 720, H = 200, LEFT = 8, BASE = 170
  const slot = (W - LEFT * 2) / 24
  const hourPeak = $derived(data ? Math.max(1, ...data.today_by_hour, ...data.usual_by_hour) : 1)
  const rise = (value: number) => (value / hourPeak) * (BASE - 12)
  const usualLine = $derived(
    data ? data.usual_by_hour.map((v, hour) => `${LEFT + slot * (hour + 0.5)},${BASE - rise(v)}`).join(" ") : "",
  )
  const dayPeak = $derived(data ? Math.max(1, ...data.daily.map((d) => d.detections)) : 1)
</script>

{#if failed}
  <p class="quiet note">The numbers didn't load. Reload the page to try again.</p>
{:else if data}
  <div class="sheet">
    <section>
      <h2>Calls and birds</h2>
      <table>
        <thead>
          <tr><th scope="col">Period</th><th scope="col" class="n">Calls</th><th scope="col" class="n">Birds</th></tr>
        </thead>
        <tbody>
          {#each periods as period (period.label)}
            <tr>
              <th scope="row">{period.label}</th>
              <td class="n">{count(period.tally.detections)}</td>
              <td class="n">{count(period.tally.species)}</td>
            </tr>
          {/each}
        </tbody>
      </table>
    </section>

    <section>
      <h2>Heard most {heard ? windowPhrase(heard.hours) : ""}</h2>
      <ol class="ranked">
        {#each top as bird (bird.sci)}
          <li>
            <button class="plain" onclick={() => onpick(bird.sci)}>{bird.com}</button>
            <span class="bar" style="width:{(bird.n / topMost) * 100}%"></span>
            <span class="n">{count(bird.n)}</span>
          </li>
        {:else}
          <li class="quiet">Nothing yet.</li>
        {/each}
      </ol>
    </section>

    <section class="wide">
      <h2>Today, hour by hour</h2>
      <p class="quiet">Bars are today's calls. The line is the average of the last seven days.</p>
      <svg viewBox="0 0 {W} {H}" role="img" aria-label="Calls per hour today against the weekly average">
        <line x1={LEFT} x2={W - LEFT} y1={BASE} y2={BASE} class="axis" />
        {#each data.today_by_hour as value, hour (hour)}
          <rect
            x={LEFT + slot * hour + 2}
            width={slot - 4}
            y={BASE - rise(value)}
            height={rise(value)}
            rx="2"
            class:later={hour > data.this_hour}
          >
            <title>{hourName(hour)}: {count(value)} calls</title>
          </rect>
        {/each}
        <polyline points={usualLine} class="usual" />
        {#each [0, 6, 12, 18] as hour (hour)}
          <text x={LEFT + slot * hour + 2} y={H - 8}>{hourName(hour)}</text>
        {/each}
        <text x={W - LEFT} y="12" text-anchor="end">peak {count(Math.round(hourPeak))} an hour</text>
      </svg>
    </section>

    <section class="wide">
      <h2>Day by day</h2>
      <div class="days" role="img" aria-label="Calls per day over the last thirty days">
        {#each data.daily as day (day.day)}
          <div class="day" title="{date(day.day)}: {count(day.detections)} calls, {day.species} birds">
            <span style="height:{(day.detections / dayPeak) * 100}%"></span>
          </div>
        {/each}
      </div>
      {#if data.daily.length}
        <p class="quiet ends"><span>{date(data.daily[0].day)}</span><span>{date(data.daily[data.daily.length - 1].day)}</span></p>
      {/if}
    </section>

    <section class="wide">
      <h2>Newest arrivals</h2>
      <ul class="arrivals">
        {#each data.newest as bird (bird.sci)}
          <li>
            <button class="plain" onclick={() => onpick(bird.sci)}>{bird.com}</button>
            <span class="quiet">first heard {date(bird.first)}</span>
          </li>
        {/each}
      </ul>
    </section>
  </div>
{/if}

<style>
  .note { margin-top: 3rem; }
  .sheet {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(min(100%, 22rem), 1fr));
    gap: 2.5rem clamp(1.5rem, 5vw, 4rem);
    margin-top: clamp(1.5rem, 5vh, 3rem);
    max-width: 68rem;
  }
  .wide { grid-column: 1 / -1; }
  h2 { font-size: 1.5rem; margin-bottom: 0.75rem; }
  table { width: 100%; border-collapse: collapse; }
  th, td { padding: 0.5rem 0; border-bottom: 1px solid var(--av-line); text-align: left; font-weight: 400; }
  thead th { font-size: 0.85rem; color: var(--av-soft); }
  .n { text-align: right; font-variant-numeric: tabular-nums; }
  .ranked { list-style: none; margin: 0; padding: 0; }
  .ranked li {
    position: relative;
    display: flex;
    justify-content: space-between;
    gap: 1rem;
    padding: 0.5rem 0;
    border-bottom: 1px solid var(--av-line);
  }
  .bar {
    position: absolute;
    left: 0;
    bottom: -1px;
    height: 2px;
    background: var(--av-indigo);
  }
  svg { display: block; width: 100%; height: auto; margin-top: 0.75rem; overflow: visible; }
  .axis { stroke: var(--av-line); }
  rect { fill: var(--av-ink); }
  rect.later { fill: var(--av-line); }
  .usual { fill: none; stroke: var(--av-indigo); stroke-width: 2; stroke-linejoin: round; }
  text { fill: var(--av-soft); font-size: 12px; }
  .days { display: flex; align-items: flex-end; gap: 3px; height: 7rem; border-bottom: 1px solid var(--av-line); }
  .day { flex: 1; height: 100%; display: flex; align-items: flex-end; max-width: 2.5rem; }
  .day span { width: 100%; min-height: 2px; background: var(--av-ink); border-radius: 2px 2px 0 0; }
  .ends { display: flex; justify-content: space-between; font-size: 0.85rem; margin-top: 0.35rem; }
  .arrivals {
    list-style: none;
    margin: 0;
    padding: 0;
    display: grid;
    grid-template-columns: repeat(auto-fill, minmax(15rem, 1fr));
    gap: 0.75rem 2rem;
  }
  .arrivals li { display: flex; flex-direction: column; }
  .plain {
    border: 0;
    padding: 0;
    background: none;
    text-align: left;
    color: var(--av-ink);
    text-decoration: underline;
    text-decoration-color: var(--av-line);
    text-underline-offset: 0.2em;
    cursor: pointer;
  }
  .plain:hover { text-decoration-color: var(--av-indigo); }
</style>
