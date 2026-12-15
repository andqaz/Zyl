/* Сравнение времени создания и распаковки ZIP на полном профиле.
   Использует те же медианы, что и подробный отчёт в benchmarks.js. */
const speed = (() => {
  const id = name => document.getElementById(name);
  const dialog = id('measurements');
  const tasks = ['extract', 'create'];
  const buttons = [...id('speed-tasks').children];
  let task = 'extract';
  let language;

  /** Показывает один замер. Отношение рассчитано до округления времени. */
  function update(lang) {
    language = lang;
    const copy = speedCopy[lang];
    const sample = siteBenchmarks.find(row => row.format === 'ZIP · 24 CPU' && row.task === task);
    const seconds = value => value.toLocaleString(lang, {
      minimumFractionDigits: 2, maximumFractionDigits: 2
    }) + ' ' + flightCopy[lang].seconds;
    const ratio = (sample.other / sample.zyl).toLocaleString(lang, {maximumFractionDigits: 1});
    id('speed-files').textContent = copy.files;
    id('speed-time').textContent = copy.time.replace('@', seconds(sample.zyl));
    id('speed-claim').textContent = copy[task].replace('#', ratio);
    id('speed-legend').textContent = copy.legend;
    id('speed-conditions').textContent = copy.conditions;
    id('show-tests').textContent = copy.more;
    id('close-tests').setAttribute('aria-label', copy.close);
    buttons.forEach((button, i) => {
      button.textContent = i ? copy.zip : copy.unzip;
      button.setAttribute('aria-pressed', String(tasks[i] === task));
    });
    const times = [sample.zyl, sample.other, sample.extra[0][1]];
    const longest = Math.max(...times);
    const chart = id('speed-bars');
    chart.replaceChildren(...[`Zyl ${sample.version}`, '7-Zip 26.06', 'Windows tar'].map((name, i) => {
      const row = document.createElement('li');
      const value = document.createElement('strong');
      value.textContent = seconds(times[i]);
      const bar = document.createElement('div');
      bar.style.setProperty('--duration', times[i] / longest * 100 + '%');
      row.append(name, value, bar);
      return row;
    }));
  }

  buttons.forEach((button, i) => {
    button.onclick = () => {
      if (task === tasks[i]) return;
      task = tasks[i];
      update(language);
    };
  });
  id('show-tests').onclick = () => dialog.showModal();
  id('close-tests').onclick = () => dialog.close();
  return {update};
})();
