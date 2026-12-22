/* Замеры ядра 2.0.3 на 2 000 файлах. В исходных данных время указано в мс.
 * Диаграмма и подробные таблицы используют одну и ту же медиану. */
const medians = {"en": "Median of 3 runs", "ru": "Медиана 3 запусков", "kk": "3 өлшемнің медианасы", "de": "Median aus 3 Durchläufen", "es": "Mediana de 3 pruebas", "fr": "Médiane de 3 essais", "it": "Mediana di 3 prove", "pt": "Mediana de 3 testes", "zh": "3 次测试的中位数", "ja": "3 回の中央値", "ko": "3회 측정 중앙값"};
const benchmarkReport = 'https://github.com/andqaz/Zyl/blob/main/bench/shared-203/README.md';
// Размеры контрольных файлов общие для всех систем. В bytes хранятся результаты создания.
const referenceSizes = {ZIP: 33728521, '7z': 33156378};
const measurements = [
  {"os": "Windows", "codec": "ZIP", "tools": ["Zyl 2.0.3", "7-Zip 26.06", "Windows tar"], "pack": [98.956, 196.273, 907.831], "extract": [579.772, 1020.198, 717.732], "bytes": [33793653, 33807206, 33886977]},
  {"os": "Windows", "codec": "7z", "tools": ["Zyl 2.0.3", "7-Zip 26.06"], "pack": [764.989, 1173.586], "extract": [625.027, 1001.751], "bytes": [33277484, 33156379]},
  {"os": "Windows", "codec": "ZYL", "tools": ["Zyl 2.0.3"], "pack": [274.586], "extract": [641.529], "bytes": [33386509]},
  {"os": "macOS", "codec": "ZIP", "tools": ["Zyl 2.0.3", "7-Zip 26.06", "ditto"], "pack": [53.581, 297.416, 782.076], "extract": [104.661, 249.145, 467.867], "bytes": [33793653, 33807206, 33821561]},
  {"os": "macOS", "codec": "7z", "tools": ["Zyl 2.0.3", "7-Zip 26.06"], "pack": [478.571, 2039.526], "extract": [123.653, 259.001], "bytes": [33279488, 33159851]},
  {"os": "macOS", "codec": "ZYL", "tools": ["Zyl 2.0.3"], "pack": [113.53], "extract": [98.952], "bytes": [33255846]},
  {"os": "Ubuntu", "codec": "ZIP", "tools": ["Zyl 2.0.3", "7-Zip 26.06", "File Roller (GUI)"], "pack": [55.937, 539.549, 1509.763], "extract": [35.655, 117.077, 1063.305], "bytes": [33793653, 33807206, 33832956]},
  {"os": "Ubuntu", "codec": "7z", "tools": ["Zyl 2.0.3", "7-Zip 26.06"], "pack": [745.826, 1671.783], "extract": [111.63, 205.002], "bytes": [33279476, 33159681]},
  {"os": "Ubuntu", "codec": "ZYL", "tools": ["Zyl 2.0.3"], "pack": [92.671], "extract": [55.073], "bytes": [33251657]}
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
  document.getElementById('benchmark-context').textContent = measurementContext(sample,lang);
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
