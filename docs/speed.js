/* Карточки скорости и окно сравнения используют выборку из benchmarks.js. */
function fileCount(n, lang) {
  return speedCopy[lang].files.replace(/[0-9][0-9 ,.  ]*[0-9]/, () =>
    n.toLocaleString(lang, {useGrouping:true}));
}

function benchmarkContext(os, lang) {
  const hosts = {
    Windows: 'Windows 11 · Core Ultra 9 285K',
    macOS: 'macOS 27.3 · M1 Pro',
    Ubuntu: 'Ubuntu 26.04 · VMware · 8 vCPU'
  };
  return hosts[os]+' · '+fileCount(2000,lang)+' · '+medians[lang];
}

// При распаковке все программы читают один и тот же файл.
const sharedInput = {
  ru:'Один и тот же архив', en:'Same archive', kk:'Бірдей архив', de:'Dasselbe Archiv',
  es:'Mismo archivo', fr:'Même archive', it:'Stesso archivio', pt:'Mesmo arquivo',
  zh:'同一压缩包', ja:'同一のアーカイブ', ko:'동일한 압축 파일'
};

const guiStartup = {
  ru:'С запуском интерфейса File Roller', en:'Includes File Roller GUI startup',
  kk:'File Roller интерфейсін іске қосу уақытымен', de:'Inkl. Start der File Roller-Oberfläche',
  es:'Incluye el inicio de la interfaz de File Roller', fr:'Démarrage de l’interface File Roller inclus',
  it:'Avvio dell’interfaccia di File Roller incluso', pt:'Inclui o início da interface do File Roller',
  zh:'含 File Roller 图形界面启动时间', ja:'File Roller の GUI 起動時間を含む', ko:'File Roller GUI 시작 시간 포함'
};

function measurementContext(sample, lang) {
  const context = benchmarkContext(sample.os, lang);
  return sample.tools.includes('File Roller (GUI)') ? context+' · '+guiStartup[lang] : context;
}

function archiveSize(sample, i, lang) {
  const line = document.createElement('small');
  line.className = 'zyl-stats';
  const bytes = sample.referenceBytes ?? sample.bytes[i];
  const size = (bytes/1e6).toLocaleString(lang,{maximumFractionDigits:2});
  const label = sample.referenceBytes ? sharedInput[lang] : zylSpeedCopy[lang].archive;
  line.textContent = label+' '+size+' MB';
  return line;
}

const speed = (() => {
  const id = name => document.getElementById(name);
  const dialog = id('measurements');
  const tasks = ['extract', 'create'];
  const buttons = [...id('speed-tasks').children];
  const formats = id('speed-formats');
  const codecs = [...formats.children].map(button => button.textContent);
  const requested = new URLSearchParams(location.search).get('format')?.toLowerCase();
  let codec = codecs.find(name => name.toLowerCase() === requested) || 'ZIP';
  let mac, linux;
  let selected;
  let index = 0;
  let language;

  /** Синхронизирует выбор платформы и формата с таблицей измерений. */
  function update(lang, useMac = mac, useLinux = linux) {
    mac = useMac;
    linux = useLinux;
    language = lang;
    const os = linux ? 'Ubuntu' : mac ? 'macOS' : 'Windows';
    const task = tasks[index];
    selected = siteBenchmarks.find(row => row.os === os && row.codec === codec && row.task === task);
    const copy = speedCopy[lang];
    const seconds = value => value.toLocaleString(lang, {
      minimumFractionDigits: 3, maximumFractionDigits: 5
    })+' '+flightCopy[lang].seconds;
    const actions = [copy.unzip,copy.zip].map(label => label.replace('ZIP',codec));
    id('speed-format').textContent = selected.format;
    id('speed-files').textContent = fileCount(2000,lang);
    id('speed-time').textContent = copy.time.replace('@',seconds(selected.times[0]));
    id('speed-claim').textContent = actions[index]+' · '+archiveSize(selected,0,lang).textContent;
    id('speed-legend').textContent = selected.tools.length > 1 ? copy.legend : '';
    id('speed-conditions').textContent = measurementContext(selected,lang);
    id('show-tests').textContent = copy.more;
    id('close-tests').setAttribute('aria-label',copy.close);
    [...formats.children].forEach((button,i) => button.setAttribute('aria-pressed',String(codecs[i] === codec)));
    buttons.forEach((button,i) => {
      button.hidden = i >= actions.length;
      button.textContent = actions[i] || '';
      button.setAttribute('aria-pressed',String(i === index));
    });
    const {times,tools} = selected;
    const longest = Math.max(...times);
    const chart = id('speed-bars');
    chart.replaceChildren(...tools.map((name, i) => {
      const row = document.createElement('li');
      const value = document.createElement('strong');
      value.textContent = seconds(times[i]);
      const bar = document.createElement('div');
      bar.style.setProperty('--duration', times[i] / longest * 100 + '%');
      row.append(name, value, bar);
      if (!selected.referenceBytes && tools.length <= 2) row.append(archiveSize(selected,i,lang));
      return row;
    }));
  }

  [...formats.children].forEach((button, i) => {
    button.onclick = () => {
      codec = codecs[i];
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
    field.selectedIndex = siteBenchmarks.indexOf(selected) + 1;
    field.dispatchEvent(new Event('change'));
    dialog.showModal();
  };
  id('close-tests').onclick = () => dialog.close();
  return {update};
})();
