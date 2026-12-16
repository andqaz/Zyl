/* Замеры берутся из benchmarks.js. У разных операций на Mac разные наборы. */
function fileCount(n, lang) {
  return speedCopy[lang].files.replace(/[0-9][0-9 ,.  ]*[0-9]/, () =>
    n.toLocaleString(lang, {useGrouping:true}));
}

function macContext(sample, lang) {
  return `MacBook Pro 16″ (2021) · M1 Pro · 16 GB · macOS 27.2.1 · ${fileCount(sample.files,lang)}. ${macSpeedCopy[lang].method}`;
}

const speed = (() => {
  const id = name => document.getElementById(name);
  const dialog = id('measurements');
  const tasks = ['extract', 'create'];
  const buttons = [...id('speed-tasks').children];
  const systems = [...id('speed-systems').children];
  const platform = new URLSearchParams(location.search).get('platform');
  let mac = platform === 'macos' || (platform !== 'windows' &&
    /Mac/.test(navigator.platform) && navigator.maxTouchPoints < 2);
  let index = 0;
  let language;

  /** Показывает один замер. Отношение рассчитано до округления времени. */
  function update(lang) {
    language = lang;
    const copy = speedCopy[lang];
    const task = tasks[index];
    const sample = mac ? macSamples[index] : siteBenchmarks.find(row => row.format === 'ZIP · 24 CPU' && row.task === task);
    const seconds = value => value.toLocaleString(lang, {
      minimumFractionDigits: mac ? 3 : 2, maximumFractionDigits: mac ? 3 : 2
    }) + ' ' + flightCopy[lang].seconds;
    const ratio = (sample.other / sample.zyl).toLocaleString(lang, {maximumFractionDigits: 1});
    const text = macSpeedCopy[lang];
    const saving = (1-sample.zyl/sample.other).toLocaleString(lang,{style:'percent'});
    systems.forEach((button,i) => button.setAttribute('aria-pressed', String(i === Number(mac))));
    id('speed-format').textContent = mac ? sample.format : 'Windows · ZIP';
    id('speed-files').textContent = mac ? fileCount(sample.files, lang) : copy.files;
    id('speed-time').textContent = copy.time.replace('@', seconds(sample.zyl));
    id('speed-claim').textContent = mac
      ? text.claim.replace('@', text.actions[index]).replace('%',saving)
      : copy[task].replace('#', ratio);
    id('speed-legend').textContent = copy.legend;
    id('speed-conditions').textContent = mac ? macContext(sample, lang) : copy.conditions;
    id('show-tests').textContent = copy.more;
    id('close-tests').setAttribute('aria-label', copy.close);
    buttons.forEach((button, i) => {
      button.hidden = i === 2 && !mac;
      button.textContent = [copy.unzip,copy.zip,copy.unzip.replace('ZIP','7z')][i];
      button.setAttribute('aria-pressed', String(i === index));
    });
    const times = [sample.zyl, sample.other, ...(sample.extra || []).map(pair => pair[1])];
    const longest = Math.max(...times);
    const chart = id('speed-bars');
    const tools = [`Zyl ${sample.version}`, sample.tool || '7-Zip 26.06', ...(sample.extra || []).map(pair => pair[0])];
    chart.replaceChildren(...tools.map((name, i) => {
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
      index = i;
      update(language);
    };
  });
  systems.forEach((button,i) => {
    button.onclick = () => {
      mac = Boolean(i);
      if (!mac && index === 2) index = 0;
      const url = new URL(location.href);
      url.searchParams.set('platform', mac ? 'macos' : 'windows');
      history.replaceState(history.state, '', url);
      update(language);
    };
  });
  id('show-tests').onclick = () => {
    const field = id('benchmark-case');
    field.selectedIndex = mac ? siteBenchmarks.indexOf(macSamples[index]) + 1 : 0;
    field.dispatchEvent(new Event('change'));
    dialog.showModal();
  };
  id('close-tests').onclick = () => dialog.close();
  return {update};
})();
