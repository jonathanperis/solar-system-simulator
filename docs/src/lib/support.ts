const copyText = async (value: string): Promise<boolean> => {
  try {
    if (navigator.clipboard && typeof navigator.clipboard.writeText === 'function') {
      await navigator.clipboard.writeText(value);
      return true;
    }
  } catch {
    // Fall through to execCommand fallback.
  }
  try {
    const ta = document.createElement('textarea');
    ta.value = value;
    ta.setAttribute('readonly', '');
    ta.setAttribute('aria-hidden', 'true');
    ta.className = 'sr-only';
    document.body.appendChild(ta);
    ta.select();
    ta.setSelectionRange(0, value.length);
    const ok = document.execCommand('copy');
    ta.remove();
    return ok;
  } catch {
    return false;
  }
};

const selectKey = (el: HTMLElement | null): void => {
  const sel = window.getSelection?.();
  if (!el || !sel) return;
  const range = document.createRange();
  range.selectNodeContents(el);
  sel.removeAllRanges();
  sel.addRange(range);
};

export function mountSupportCopy(root: Document | ParentNode = document): void {
  root.querySelectorAll<HTMLButtonElement>('[data-pix-copy]').forEach((btn) => {
    if (btn.dataset.pixBound === '1') return;
    btn.dataset.pixBound = '1';
    const label = btn.querySelector('span');
    const group = btn.closest('.support-pix');
    const keyEl = group?.querySelector<HTMLElement>('[data-pix-key]') ?? null;
    const statusEl = group?.querySelector<HTMLElement>('[data-pix-status]') ?? null;
    let timer = 0;

    btn.addEventListener('click', async () => {
      const value = (keyEl?.textContent ?? '').trim();
      if (!value) return;
      const ok = await copyText(value);
      selectKey(keyEl);
      if (ok) {
        btn.classList.add('is-done');
        if (label) label.textContent = 'Copied';
        if (statusEl) statusEl.textContent = 'Pix key copied';
      } else if (statusEl) {
        statusEl.textContent = 'Key selected — press Ctrl/Cmd + C';
      }
      window.clearTimeout(timer);
      timer = window.setTimeout(() => {
        btn.classList.remove('is-done');
        if (label) label.textContent = 'Copy Pix key';
        if (statusEl) statusEl.textContent = '';
      }, 2000);
    });
  });
}
