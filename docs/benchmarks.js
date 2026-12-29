/* Замеры ядра 2.1.1 на 2 000 файлах. В исходных данных время указано в мс.
 * Диаграмма и подробные таблицы используют одну и ту же медиану. */
const medians = {"en": "Median of 3 runs", "ru": "Медиана 3 запусков", "kk": "3 өлшемнің медианасы", "de": "Median aus 3 Durchläufen", "es": "Mediana de 3 pruebas", "fr": "Médiane de 3 essais", "it": "Mediana di 3 prove", "pt": "Mediana de 3 testes", "zh": "3 次测试的中位数", "ja": "3 回の中央値", "ko": "3회 측정 중앙값"};
const benchmarkReport = 'https://github.com/andqaz/Zyl/blob/main/bench/shared-211/README.md';
// Размеры контрольных файлов общие для всех систем. В bytes хранятся результаты создания.
const referenceSizes = {ZIP: 33728521, '7z': 33158341};
const measurements = [
  {"os": "Windows", "codec": "ZIP", "tools": ["Zyl 2.1.1", "7-Zip 26.06", "Windows tar"], "pack": [80.345, 187.017, 938.79], "extract": [549.654, 1125.963, 811.321], "bytes": [33793653, 33807206, 33886977]},
  {"os": "Windows", "codec": "7z", "tools": ["Zyl 2.1.1", "7-Zip 26.06"], "pack": [700.415, 1230.014], "extract": [611.463, 1120.105], "bytes": [33277500, 33156350]},
  {"os": "macOS", "codec": "ZIP", "tools": ["Zyl 2.1.1", "7-Zip 26.06", "ditto"], "pack": [47.137, 286.495, 772.675], "extract": [115.494, 258.222, 529.433], "bytes": [33793653, 33807206, 33821561]},
  {"os": "macOS", "codec": "7z", "tools": ["Zyl 2.1.1", "7-Zip 26.06"], "pack": [467.88, 2025.663], "extract": [121.993, 263.848], "bytes": [33279459, 33158492]},
  {"os": "Ubuntu", "codec": "ZIP", "tools": ["Zyl 2.1.1", "7-Zip 26.06", "Info-ZIP"], "pack": [58.258, 549.537, 773.715], "extract": [19.627, 116.522, 315.147], "bytes": [33793653, 33807206, 33832956]},
  {"os": "Ubuntu", "codec": "7z", "tools": ["Zyl 2.1.1", "7-Zip 26.06"], "pack": [658.876, 1822.762], "extract": [114.612, 209.579], "bytes": [33279482, 33158476]}
];
const siteBenchmarks = measurements.flatMap(row => ['create','extract'].map(task => {
  const times = (task === 'create' ? row.pack : row.extract).map(ms => ms / 1000);
  const referenceBytes = task === 'extract' ? referenceSizes[row.codec] : undefined;
  return {...row, task, referenceBytes, format: row.os+' · '+row.codec, times};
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
  const ratio = document.getElementById('ratio');
  const peer = sample.tools.length - 1;
  ratio.parentElement.hidden = peer === 0;
  ratio.textContent = peer ? format(sample.times[peer] / sample.times[0], 2) : '';
  const title = peer ? sample.tools[peer]+' / '+sample.tools[0] : sample.tools[0];
  document.getElementById('benchmark-summary').textContent = title+' · '+copy[sample.task];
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
