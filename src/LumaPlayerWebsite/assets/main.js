(() => {
  'use strict';
  const data = JSON.parse(document.getElementById('page-data').textContent);
  const menu = document.querySelector('.menu-toggle');
  const nav = document.querySelector('.main-nav');
  const closeMenu = () => { menu.setAttribute('aria-expanded', 'false'); nav.classList.remove('is-open'); };
  menu.addEventListener('click', () => {
    const open = menu.getAttribute('aria-expanded') !== 'true';
    menu.setAttribute('aria-expanded', String(open));
    nav.classList.toggle('is-open', open);
  });
  nav.addEventListener('click', event => { if (event.target.closest('a')) closeMenu(); });
  document.addEventListener('keydown', event => { if (event.key === 'Escape') { const open = menu.getAttribute('aria-expanded') === 'true'; closeMenu(); if (open) menu.focus(); } });
  document.addEventListener('click', event => { if (!event.target.closest('.site-header')) closeMenu(); });
  nav.closest('.site-header').classList.add('nav-ready');

  const userAgent = navigator.userAgent.toLowerCase();
  const isMobile = /android|iphone|ipad|ipod/.test(userAgent) || (navigator.platform === 'MacIntel' && navigator.maxTouchPoints > 1);
  const platform = isMobile ? null : /windows/.test(userAgent) ? 'windows' : /macintosh|mac os x/.test(userAgent) ? 'macos' : /linux/.test(userAgent) ? 'linux' : null;
  if (platform) {
    document.querySelectorAll(`[data-platform="${platform}"]`).forEach(card => card.classList.add('is-recommended'));
    const note = document.querySelector('.device-note');
    if (note) note.hidden = false;
  }

  let toastTimer;
  const toast = text => {
    const element = document.querySelector('.toast');
    element.textContent = text;
    element.classList.add('is-visible');
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => element.classList.remove('is-visible'), 3000);
  };
  document.querySelectorAll('[data-copy]').forEach(button => button.addEventListener('click', async () => {
    const element = document.getElementById(button.dataset.copy);
    try {
      if (!navigator.clipboard || !window.isSecureContext) throw new Error('Clipboard unavailable');
      await navigator.clipboard.writeText(element.textContent.trim());
      toast(button.dataset.copied);
    } catch (_) {
      const selection = window.getSelection();
      const range = document.createRange();
      range.selectNodeContents(element);
      selection.removeAllRanges();
      selection.addRange(range);
      toast(data.copyFail);
    }
  }));

  const play = document.querySelector('.demo-play');
  let playbackTimer;
  let elapsed = 24;
  const stop = () => {
    clearInterval(playbackTimer);
    playbackTimer = null;
    if (!play) return;
    play.setAttribute('aria-pressed', 'false');
    play.setAttribute('aria-label', play.dataset.play);
    play.querySelector('use').setAttribute('href', '#i-play');
    document.querySelector('.hero-visual').classList.remove('is-playing');
  };
  if (play) play.addEventListener('click', () => {
    if (playbackTimer) { stop(); return; }
    play.setAttribute('aria-pressed', 'true');
    play.setAttribute('aria-label', play.dataset.pause);
    play.querySelector('use').setAttribute('href', '#i-pause');
    document.querySelector('.hero-visual').classList.add('is-playing');
    playbackTimer = setInterval(() => {
      elapsed = elapsed >= 48 ? 24 : elapsed + 1;
      document.querySelector('.demo-time').textContent = `00:${String(elapsed).padStart(2, '0')}`;
      document.querySelector('.player-timeline').style.setProperty('--progress', `${20 + ((elapsed - 24) / 24) * 45}%`);
    }, 1000);
  });
  document.addEventListener('visibilitychange', () => { if (document.hidden) stop(); });
  window.addEventListener('pagehide', stop);

  const tabs = [...document.querySelectorAll('[data-demo]')];
  const slider = document.getElementById('demo-range');
  let activeTab = 0;
  function updateDemo() {
    const value = Number(slider.value);
    document.getElementById('range-value').textContent = `${value}%`;
    const stage = document.querySelector('.detail-stage');
    const label = document.querySelector('.detail-value');
    stage.style.setProperty('--demo-pos', `${15 + value * 0.55}%`);
    stage.style.setProperty('--zoom', activeTab === 2 ? String(1 + value / 100) : '1');
    label.textContent = activeTab === 0 ? 'A — B' : activeTab === 1 ? `${(0.5 + value * 0.015).toFixed(2)}×` : `${100 + value}%`;
  }
  const activateTab = index => {
    activeTab = index;
    tabs.forEach((tab, n) => { tab.setAttribute('aria-selected', String(n === index)); tab.tabIndex = n === index ? 0 : -1; });
    document.querySelector('.detail-title').textContent = data.titles[index];
    document.querySelector('.detail-description').textContent = data.descriptions[index];
    document.getElementById('feature-panel').setAttribute('aria-labelledby', tabs[index].id);
    updateDemo();
  };
  tabs.forEach((tab, index) => {
    tab.addEventListener('click', () => activateTab(index));
    tab.addEventListener('keydown', event => {
      let next;
      if (event.key === 'ArrowRight' || event.key === 'ArrowDown') next = (index + 1) % tabs.length;
      if (event.key === 'ArrowLeft' || event.key === 'ArrowUp') next = (index + tabs.length - 1) % tabs.length;
      if (event.key === 'Home') next = 0;
      if (event.key === 'End') next = tabs.length - 1;
      if (next !== undefined) { event.preventDefault(); activateTab(next); tabs[next].focus(); }
    });
  });
  if (slider) { slider.addEventListener('input', updateDemo); updateDemo(); }
})();
