/* Галерея возможностей Zyl. Получает позицию от общего маршрута и
   меняет локализованные снимки без перехвата вертикальной прокрутки. */
const gallery = (() => {
  const standard = ['browse', 'create', 'preview', 'center', 'stack'];
  const macViews = ['quicklook', ...standard];
  const section = document.querySelector('#features');
  const pages = section.querySelector('.feature-pages');
  const picture = section.querySelector('img');
  const previous = section.querySelector('.previous');
  const next = section.querySelector('.next');
  const track = section.querySelector('.feature-track');
  let current = -1;
  let language;
  let platform;
  const linuxViews = ['archive','create','preview','settings','floating'];
  let visible = false;
  let navigate;
  const windowsViews = [...standard, 'map', 'sfx', 'sfx-progress'];
  const lengthFor = (mac, linux) => mac ? macViews.length : linux ? linuxViews.length : windowsViews.length;

  /** Переключает слайд и повторяет анимацию при входе в раздел. */
  function show(index, lang, active, system) {
    const switched = platform !== system;
    platform = system;
    const mac = platform === 'macos';
    const linux = platform === 'linux';
    const views = mac ? macViews : linux ? standard : windowsViews;
    if (current !== index || language !== lang || switched) {
      const copy = featureCopy[lang];
      const slides = copy.slides.slice();
      if (!mac && !linux) slides.push(copy.archiveMap, copy.sfx, copy.sfxProgress);
      if (mac) slides.unshift(['Quick Look', copy.quickLook]);
      if (track.childElementCount !== slides.length) {
        section.querySelector('.total').textContent = String(slides.length).padStart(2, '0');
        track.replaceChildren(...slides.map((_, i) => {
          const button = document.createElement('button');
          button.onclick = () => navigate(i);
          return button;
        }));
      }
      section.querySelector('#feature-label').textContent =
        views[index] === 'quicklook' ? 'macOS · Finder' : flightCopy[lang].stops[2];
      if (linux) {
        slides[0] = ['Zyl · Linux', 'GNOME · GTK 4 · Libadwaita. ' + slides[0][1]];
        slides[3] = copy.settings;
      }
      const [heading] = slides[index];
      if (lang !== language || switched) {
        pages.replaceChildren(...slides.map(([name, description]) => {
          const page = document.createElement('div');
          const title = document.createElement('h2');
          title.textContent = name;
          const body = document.createElement('p');
          body.className = 'feature-description';
          body.textContent = description;
          page.append(title, body);
          return page;
        }));
      }
      for (const [i, page] of [...pages.children].entries()) {
        page.setAttribute('aria-hidden', String(i !== index));
      }
      const caption = linux && index === 0 ? copy.slides[0][0] : heading;
      picture.alt = 'Zyl · ' + (linux ? 'Linux' : mac ? 'macOS' : 'Windows') + ' · ' + caption;
      const macImage = views[index] === 'quicklook' && lang === 'ru' ? 'mac-quicklook.png' : views[index] === 'browse' ? 'mac-browse.png' : 'mac-' + views[index] + '.webp';
      picture.src = 'assets/features/' + lang + '/' + (linux ? 'linux-' + linuxViews[index] + '.png' : mac ? macImage : views[index] + '.png?v=201');
      picture.classList.toggle('compact', views[index].startsWith('sfx') || views[index] === 'stack' || ((mac || linux) && views[index] === 'create'));
      section.querySelector('.count').textContent = String(index + 1).padStart(2, '0');
      previous.setAttribute('aria-label', index ? copy.prev : flightCopy[lang].stops[1]);
      next.setAttribute('aria-label', index === views.length - 1 ? flightCopy[lang].stops[3] : copy.next);
      for (const [i, button] of [...track.children].entries()) {
        button.setAttribute('aria-label', slides[i][0]);
        button.setAttribute('aria-pressed', String(i === index));
      }
      language = lang;
    }
    if (active && (!visible || switched || current !== index) && !matchMedia('(prefers-reduced-motion: reduce)').matches) {
      const direction = current > index ? -1 : 1;
      for (const [element, offset] of [[picture, 42], [pages.children[index], 10]]) {
        element.getAnimations().forEach(animation => animation.cancel());
        element.animate([
          {opacity: 0, transform: 'translateX(' + direction * offset + '%)'},
          {opacity: 1, transform: 'translateX(0)'}
        ], {duration: 520, easing: 'cubic-bezier(.16,1,.3,1)'});
      }
    }
    current = index;
    visible = active;
  }

  /** Передаёт навигацию стрелками, индикаторами и свайпом общему маршруту. */
  function connect(go) {
    previous.onclick = () => go(current - 1);
    next.onclick = () => go(current + 1);
    navigate = go;
    let start;
    section.addEventListener('touchstart', e => {
      start = e.touches.length === 1 ? e.touches[0] : null;
    }, {passive: true});
    section.addEventListener('touchend', e => {
      if (!start || e.touches.length) return;
      const dx = start.clientX - e.changedTouches[0].clientX;
      const dy = start.clientY - e.changedTouches[0].clientY;
      if (Math.abs(dx) > Math.max(45, Math.abs(dy) * 1.5)) go(current + Math.sign(dx));
      start = null;
    });
  }
  return {connect, show, lengthFor};
})();
