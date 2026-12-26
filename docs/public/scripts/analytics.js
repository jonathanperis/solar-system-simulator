// Google Analytics 4 with Consent Mode v2, loaded only by deployed main builds
// that set PUBLIC_GA_ID (V17). Lives in a static file with external CSS so the
// page Content-Security-Policy needs neither 'unsafe-inline' nor hashes.
(() => {
  const scriptEl = document.currentScript;
  const gaId = scriptEl && scriptEl.dataset ? (scriptEl.dataset.gaId || '').trim() : '';
  if (!/^G-[A-Z0-9]+$/i.test(gaId)) return;
  const STORAGE_KEY = 'jonathanperis.analytics-consent';
  window.dataLayer = window.dataLayer || [];
  function gtag() { window.dataLayer.push(arguments); }
  gtag('consent', 'default', {
    ad_storage: 'denied',
    ad_user_data: 'denied',
    ad_personalization: 'denied',
    analytics_storage: 'denied',
    functionality_storage: 'denied',
    personalization_storage: 'denied',
    security_storage: 'denied',
  });

  let loaded = false;
  const load = () => {
    if (loaded) return;
    loaded = true;
    window.gtag = gtag;
    gtag('js', new Date());
    gtag('config', gaId);
    const s = document.createElement('script');
    s.async = true;
    s.src = `https://www.googletagmanager.com/gtag/js?id=${encodeURIComponent(gaId)}`;
    s.onload = () => { if (read() !== 'granted') clearCookies(); };
    document.head.append(s);
  };
  const read = () => {
    try { return localStorage.getItem(STORAGE_KEY); } catch { return null; }
  };
  const write = (value) => {
    try { localStorage.setItem(STORAGE_KEY, value); } catch { /* Ask again next visit. */ }
  };
  const clearCookies = () => {
    for (const cookie of document.cookie.split(';')) {
      const name = cookie.split('=')[0].trim();
      if (name === '_ga' || name.startsWith('_ga_')) {
        for (const domain of ['', `; domain=${location.hostname}`, `; domain=.${location.hostname}`]) {
          document.cookie = `${name}=; max-age=0; path=/${domain}`;
        }
      }
    }
  };

  const banner = document.getElementById('analytics-consent');
  const apply = (choice) => {
    if (choice === 'granted') {
      window.gtag = gtag;
      gtag('consent', 'update', { analytics_storage: 'granted' });
      load();
    } else {
      if (loaded) {
        gtag('consent', 'update', { analytics_storage: 'denied' });
        delete window.gtag;
      }
      clearCookies();
    }
  };

  const saved = read();
  if (saved === 'granted' || saved === 'denied') apply(saved);
  else if (banner) banner.hidden = false;

  let opener = null;
  const closeBanner = () => {
    if (!banner) return;
    banner.hidden = true;
    if (typeof HTMLElement !== 'undefined' && opener instanceof HTMLElement && !opener.hidden) {
      opener.focus();
    } else if (
      typeof HTMLElement !== 'undefined' &&
      document.activeElement instanceof HTMLElement &&
      typeof banner.contains === 'function' &&
      banner.contains(document.activeElement)
    ) {
      document.activeElement.blur();
    }
    opener = null;
  };

  if (banner) {
    banner.addEventListener('click', (event) => {
      const target = typeof Element !== 'undefined' && event.target instanceof Element
        ? event.target.closest('[data-consent]')
        : null;
      const choice = target && target.getAttribute('data-consent');
      if (!choice) return;
      write(choice);
      apply(choice);
      closeBanner();
    });
    banner.addEventListener('keydown', (event) => {
      if (event.key === 'Escape') closeBanner();
    });
  }
  for (const button of document.querySelectorAll('[data-analytics-settings]')) {
    button.hidden = false;
    button.addEventListener('click', () => {
      if (!banner) return;
      const dialog = typeof button.closest === 'function' ? button.closest('dialog') : null;
      if (dialog && dialog.open && typeof dialog.close === 'function') {
        dialog.close();
        opener = (dialog.id && typeof document.querySelector === 'function'
          ? document.querySelector(`[data-open-panel="${dialog.id}"]`)
          : null) || null;
      } else {
        opener = button;
      }
      banner.hidden = false;
      const first = banner.querySelector('[data-consent]');
      if (typeof HTMLElement !== 'undefined' && first instanceof HTMLElement) first.focus();
    });
  }
})();
