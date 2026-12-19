// Сохраняет опубликованные адреса языковых страниц и якоря прежнего руководства.
(() => {
  const page = location.pathname.split('/').pop();
  const language = { 'en.html': 'en', 'kk.html': 'kk' }[page];
  if (language && !location.hash) {
    const home = new URL('./', location.href);
    home.search = location.search;
    home.searchParams.set('lang', language);
    location.replace(home);
  } else if (!language && ['#install', '#mac-install', '#release-110', '#download'].includes(location.hash)) {
    location.replace('guide-ru.html' + location.search + location.hash);
  }
})();
