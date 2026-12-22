/* Замеры берутся из benchmarks.js. Все серии содержат по 2000 файлов. */
function fileCount(n, lang) {
  return speedCopy[lang].files.replace(/[0-9][0-9 ,.  ]*[0-9]/, () =>
    n.toLocaleString(lang, {useGrouping:true}));
}

function macContext(sample, lang) {
  return `MacBook Pro 16″ (2021) · M1 Pro · 16 GB · macOS 27.3 · ${fileCount(sample.files,lang)}. ${medians[lang]}`;
}

// Контекст и показатели ZYL одинаковы в диаграмме и в подробной таблице.
function zylContext(sample, lang) {
  const host = linuxSamples.includes(sample) ? 'Ubuntu 26.04 · VMware' : 'Windows x64 · Core Ultra 9 285K';
  return host + ' · ' + sample.cpu + ' CPU · ' +
    fileCount(sample.files, lang) + ' · ' + medians[lang];
}

function zylStats(sample, i, lang) {
  const line = document.createElement('small');
  line.className = 'zyl-stats';
  const copy = zylSpeedCopy[lang];
  const decimal = value => value.toLocaleString(lang, {maximumFractionDigits:2});
  const size = copy.archive + ' ' + decimal(sample.bytes[i]/1e6) + '\u202fMB';
  if (!sample.ram) { line.textContent = size; return line; }
  const peak = copy.peak + ' ' + decimal(sample.ram[i]) + '\u202fMiB';
  line.append(size, document.createElement('wbr'), ' · ' + peak);
  return line;
}

const speed = (() => {
  const id = name => document.getElementById(name);
  const dialog = id('measurements');
  const tasks = ['extract', 'create'];
  const buttons = [...id('speed-tasks').children];
  const formats = id('speed-formats');
  let dense = new URLSearchParams(location.search).get('format') !== 'zip';
  let mac, linux;
  let selected;
  let index = 0;
  let language;

  /** Показывает один замер. Отношение рассчитано до округления времени. */
  function update(lang, useMac = mac, useLinux = linux) {
    mac = useMac;
    linux = useLinux;
    if (index === 2) index = 0;
    const zyl = linux || (!mac && dense);
    formats.hidden = mac || linux;
    [...formats.children].forEach((button,i) => button.setAttribute('aria-pressed', String(i === Number(!dense))));
    language = lang;
    const copy = speedCopy[lang];
    const task = tasks[index];
    const sample = linux ? linuxSamples[index] : zyl ? zylSamples[index] : mac ? macSamples[index] :
      siteBenchmarks.find(row => row.format === 'ZIP · 24 CPU' && row.task === task);
    selected = sample;
    const local = zylSpeedCopy[lang];
    const seconds = value => value.toLocaleString(lang, {
      minimumFractionDigits: mac ? 3 : 2, maximumFractionDigits: mac ? 3 : 2
    }) + ' ' + flightCopy[lang].seconds;
    id('speed-format').textContent = linux ? sample.format : zyl ? 'Windows · ZYL' : mac ? sample.format : 'Windows · ZIP';
    id('speed-files').textContent = mac || zyl ? fileCount(sample.files, lang) : copy.files;
    id('speed-time').textContent = copy.time.replace('@', seconds(sample.zyl));
    const operation = sample.task === 'create' ? copy.zip : copy.unzip;
    id('speed-claim').textContent = zyl
      ? operation.replace('ZIP','ZYL') + ' · ' + local.archive + ' ' + (sample.bytes[0]/1e6).toLocaleString(lang,{maximumFractionDigits:2}) + ' MB'
      : operation + ' · ' + (mac ? 'MacBook Pro M1 Pro' : 'Windows 11');
    id('speed-legend').textContent = copy.legend;
    id('speed-conditions').textContent = zyl ? zylContext(sample, lang) : mac ? macContext(sample, lang) : copy.conditions;
    id('show-tests').textContent = copy.more;
    id('close-tests').setAttribute('aria-label', copy.close);
    buttons.forEach((button, i) => {
      button.hidden = i === 2;
      button.textContent = zyl ? (i === 0 ? copy.zip : copy.unzip).replace('ZIP','ZYL')
        : [copy.unzip,copy.zip,copy.unzip.replace('ZIP','7z')][i];
      button.setAttribute('aria-pressed', String(i === index));
    });
    const times = [sample.zyl, sample.other, ...(sample.extra || []).map(pair => pair[1])];
    const longest = Math.max(...times);
    const chart = id('speed-bars');
    const tools = [zyl ? 'Zyl 2.0.0 · ZYL' : `Zyl ${sample.version}`, sample.tool || '7-Zip 26.06', ...(sample.extra || []).map(pair => pair[0])];
    chart.replaceChildren(...tools.map((name, i) => {
      const row = document.createElement('li');
      const value = document.createElement('strong');
      value.textContent = seconds(times[i]);
      const bar = document.createElement('div');
      bar.style.setProperty('--duration', times[i] / longest * 100 + '%');
      row.append(name, value, bar);
      if (zyl) row.append(zylStats(sample, i, lang));
      return row;
    }));
  }

  [...formats.children].forEach((button, i) => {
    button.onclick = () => {
      dense = i === 0;
      index = 0;
      update(language);
    };
  });
  buttons.forEach((button, i) => {
    button.onclick = () => {
      index = i;
      update(language);
    };
  });
  id('show-tests').onclick = () => {
    const field = id('benchmark-case');
    field.selectedIndex = linux || mac || dense ? siteBenchmarks.indexOf(selected) + 1 : 0;
    field.dispatchEvent(new Event('change'));
    dialog.showModal();
  };
  id('close-tests').onclick = () => dialog.close();
  return {update};
})();
