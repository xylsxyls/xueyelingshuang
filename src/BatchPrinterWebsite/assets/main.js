(() => {
  'use strict';
  const menu = document.querySelector('.menu-toggle');
  const nav = document.querySelector('.main-nav');
  const closeMenu = () => {
    menu?.setAttribute('aria-expanded', 'false');
    nav?.classList.remove('is-open');
  };
  menu?.addEventListener('click', () => {
    const open = menu.getAttribute('aria-expanded') !== 'true';
    menu.setAttribute('aria-expanded', String(open));
    nav.classList.toggle('is-open', open);
  });
  nav?.querySelectorAll('a').forEach(link => link.addEventListener('click', closeMenu));
  document.addEventListener('keydown', event => { if (event.key === 'Escape') closeMenu(); });
  document.addEventListener('click', event => {
    if (!nav?.contains(event.target) && !menu?.contains(event.target)) closeMenu();
  });

  let toastTimer;
  const toast = message => {
    const element = document.getElementById('toast');
    if (!element) return;
    clearTimeout(toastTimer);
    element.textContent = message;
    element.classList.add('is-visible');
    toastTimer = setTimeout(() => element.classList.remove('is-visible'), 3000);
  };
  document.querySelectorAll('[data-copy]').forEach(button => {
    button.addEventListener('click', async () => {
      const en = document.body.dataset.language === 'en';
      try {
        if (!navigator.clipboard || !window.isSecureContext) throw new Error('Clipboard unavailable');
        await navigator.clipboard.writeText(button.dataset.copy);
        toast(en ? 'SHA-256 copied' : 'SHA-256 校验值已复制');
      } catch {
        const code = button.closest('.checksum')?.querySelector('code');
        if (code) {
          const selection = window.getSelection();
          const range = document.createRange();
          range.selectNodeContents(code);
          selection.removeAllRanges();
          selection.addRange(range);
        }
        toast(en ? 'Checksum selected. Press Ctrl+C / ⌘C to copy.' : '已选中校验值，请按 Ctrl+C / ⌘C 复制。');
      }
    });
  });

  // Recommend the visitor's platform without hiding the other choices.
  const platform = navigator.userAgentData?.platform || navigator.platform || '';
  const key = /mac/i.test(platform) ? 'macos' : /linux/i.test(platform) && !/android/i.test(navigator.userAgent) ? 'linux' : /win/i.test(platform) ? 'windows' : '';
  document.querySelectorAll('.platform-card').forEach(card => {
    if (card.id !== key) return;
    const hint = document.createElement('span');
    hint.className = 'device-hint';
    hint.textContent = document.body.dataset.language === 'en' ? 'Your current platform' : '你的当前系统';
    card.querySelector('h3')?.after(hint);
  });
})();
