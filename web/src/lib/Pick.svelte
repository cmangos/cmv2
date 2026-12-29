<script lang="ts" generics="T extends string | number">
  // One of a few values, all in sight.
  // `many`: how many there are of one, shown in it.
  let { label, values, name, many, value = $bindable() }: { label: string; values: readonly T[]; name: (one: T) => string; many?: (one: T) => string; value: T } = $props();
</script>

<div class="pick" role="radiogroup" aria-label={label}>
  {#each values as one (one)}
    <button type="button" class="chip" role="radio" aria-checked={value === one} onclick={() => (value = one)}>{name(one)}{#if many?.(one)}<span class="many">{many(one)}</span>{/if}</button>
  {/each}
</div>

<style>
  .pick { display: flex; flex-wrap: wrap; gap: 8px; font-weight: 400; }
  .many { color: var(--muted); font-weight: 500; }
</style>
