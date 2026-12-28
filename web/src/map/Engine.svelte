<script lang="ts">
  // What a database is kept in, seen at once.
  let { of }: { of: string } = $props();
</script>

<span class="engine {of.toLowerCase()}">{of}</span>

<style>
  .engine { flex: none; padding: 1px 8px; border-radius: 6px; font-size: 13px; font-weight: 700; color: #17171b; background: var(--faint); }
  .sqlite { background: #5db3f0; }
  .mysql { background: #f5a34a; }
  .postgresql { background: #a3b4ff; }
</style>
