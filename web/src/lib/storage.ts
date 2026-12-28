// The choices of this browser. A browser that keeps nothing (private window) still shows the page.
export function kept(name: string): string | null {
  try {
    return localStorage.getItem(`cm.${name}`);
  } catch {
    return null;
  }
}

export function keep(name: string, value: string) {
  try {
    localStorage.setItem(`cm.${name}`, value);
  } catch {
    // for this visit only, then
  }
}
