/* Замеры ядра 2.0.3 на 190 файлах. В исходных данных время указано в мс.
 * Диаграмма и подробные таблицы используют одну и ту же медиану. */
const medians = {"en": "Median of 3 runs", "ru": "Медиана 3 запусков", "kk": "3 өлшемнің медианасы", "de": "Median aus 3 Durchläufen", "es": "Mediana de 3 pruebas", "fr": "Médiane de 3 essais", "it": "Mediana di 3 prove", "pt": "Mediana de 3 testes", "zh": "3 次测试的中位数", "ja": "3 回の中央値", "ko": "3회 측정 중앙값"};
const benchmarkReport = 'https://github.com/andqaz/Zyl/blob/v2.0.3/bench/release-203/README.md';
// Системные утилиты обрабатывали ZIP с теми же 190 файлами.
// Для других форматов явно указываем формат контрольного архива.
const systemZip = {
  Windows: {"tool": "Windows tar", "pack": 229.79, "extract": 78.83, "bytes": 4207733},
  macOS: {"tool": "ditto", "pack": 288.16, "extract": 69.16, "bytes": 4204001},
  Ubuntu: {"tool": "File Roller (GUI)", "pack": 1014.42, "extract": 736.27, "bytes": 4203576}
};
const measurements = [
  {"os": "Windows", "codec": "ZIP", "tools": ["Zyl 2.0.3", "7-Zip 26.06"], "pack": [79.79, 408.1], "extract": [79.03, 129.0], "bytes": [4460692, 4114486]},
  {"os": "Windows", "codec": "7z", "tools": ["Zyl 2.0.3", "7-Zip 26.06"], "pack": [224.18, 646.82], "extract": [141.74, 149.0], "bytes": [3387816, 3197575]},
  {"os": "Windows", "codec": "ZYL", "tools": ["Zyl 2.0.3"], "pack": [72.1], "extract": [89.07], "bytes": [3712674]},
  {"os": "macOS", "codec": "ZIP", "tools": ["Zyl 2.0.3", "7-Zip 26.06"], "pack": [59.51, 458.67], "extract": [24.5, 64.04], "bytes": [4460692, 4114486]},
  {"os": "macOS", "codec": "7z", "tools": ["Zyl 2.0.3", "7-Zip 26.06"], "pack": [247.81, 829.63], "extract": [99.36, 128.93], "bytes": [3387819, 3197600]},
  {"os": "macOS", "codec": "ZYL", "tools": ["Zyl 2.0.3"], "pack": [70.7], "extract": [31.77], "bytes": [3717680]},
  {"os": "Ubuntu", "codec": "ZIP", "tools": ["Zyl 2.0.3", "7-Zip 26.00"], "pack": [43.83, 604.13], "extract": [18.59, 40.16], "bytes": [4460692, 4114486]},
  {"os": "Ubuntu", "codec": "7z", "tools": ["Zyl 2.0.3", "7-Zip 26.00"], "pack": [233.56, 834.23], "extract": [97.61, 76.61], "bytes": [3387819, 3197600]},
  {"os": "Ubuntu", "codec": "ZYL", "tools": ["Zyl 2.0.3"], "pack": [55.83], "extract": [20.32], "bytes": [3714706]}
].map(row => {
  const baseline = systemZip[row.os];
  const label = row.codec === 'ZIP' ? baseline.tool : baseline.tool+' · ZIP';
  return {
    ...row,
    tools: [...row.tools, label],
    pack: [...row.pack, baseline.pack],
    extract: [...row.extract, baseline.extract],
    bytes: [...row.bytes, baseline.bytes]
  };
});
const siteBenchmarks = measurements.flatMap(row => ['create','extract'].map(task => {
  const times = (task === 'create' ? row.pack : row.extract).map(ms => ms / 1000);
  return {...row, task, format: row.os+' · '+row.codec, times};
}));

/** Обновляет таблицу и коэффициент из одного замера, сохраняя выбор при смене языка. */
function updateBenchmark(lang, copy) {
  const field = document.getElementById('benchmark-case');
  const index = field.selectedIndex < 0 ? 0 : field.selectedIndex;
  field.setAttribute('aria-label', copy.selectTest);
  if (field.lang !== lang) {
    field.replaceChildren(new Option(copy.overview), ...siteBenchmarks.map(item =>
      new Option(item.format+' · '+copy[item.task])));
    field.selectedIndex = index;
    field.lang = lang;
  }

  const overview = index === 0;
  document.getElementById('speed-overview').hidden = !overview;
  document.getElementById('speed-detail').hidden = overview;
  document.querySelector('#speed-detail [data-copy="elapsed"]').textContent = copy.elapsed;
  if (overview) {
    const rows = siteBenchmarks.filter(sample => sample.os === 'Windows' && sample.codec === 'ZIP').map(sample => {
      const row = document.createElement('tr');
      const operation = document.createElement('th');
      operation.scope = 'row';
      operation.textContent = copy[sample.task]+' · '+sample.format;
      row.append(operation);
      const times = sample.times;
      const max = Math.max(...times.filter(Number.isFinite));
      for (const seconds of times) {
        const cell = row.insertCell();
        cell.textContent = seconds == null ? '—' : seconds.toLocaleString(lang,{minimumFractionDigits:3,maximumFractionDigits:3});
        if (seconds != null) cell.style.setProperty('--time', (100*seconds/max)+'%');
      }
      return row;
    });
    document.getElementById('overview-rows').replaceChildren(...rows);
    document.getElementById('overview-context').textContent =
      benchmarkContext('Windows',lang)+' · '+copy.seconds;
    document.getElementById('benchmark-report').href = benchmarkReport;
    return;
  }
  const sample = siteBenchmarks[index-1];
  const format = (value, digits) => value.toLocaleString(lang, {maximumFractionDigits:digits});
  document.getElementById('ratio').textContent = format(sample.times[1] / sample.times[0], 2);
  document.getElementById('benchmark-summary').textContent =
    sample.tools[1]+' / '+sample.tools[0]+' · '+copy[sample.task];
  document.getElementById('benchmark-context').textContent = benchmarkContext(sample.os,lang);
  document.getElementById('benchmark-report').href = benchmarkReport;
  const rows = sample.tools.map((tool,i) => [tool,sample.times[i]]);
  document.getElementById('benchmark-rows').replaceChildren(...rows.map(([tool,seconds], i) => {
    const row = document.createElement('tr');
    const name = document.createElement('th');
    name.scope = 'row';
    name.textContent = tool;
    name.append(archiveSize(sample, i, lang));
    const time = document.createElement('td');
    time.textContent = format(seconds,5)+' '+copy.seconds;
    row.append(name,time);
    return row;
  }));
}
