/* Привязывает глубину сцен и горизонтальной галереи к позиции документа.
   Ручное управление прерывает автополёт, сохраняя положение камеры. */
(() => {
  const $=id=>document.getElementById(id), scenes=[...document.querySelectorAll('.scene')];
  const packages=[
    ['Microsoft Store', 'microsoft-store', 'Windows 10 / 11', 'https://apps.microsoft.com/detail/9N7LX0B2LGSR'],
    ['Windows x64 · EXE', 'Windows-Setup-x64.exe', 'Windows 10 / 11'],
    ['Windows ARM64 · EXE', 'Windows-Setup-arm64.exe', 'Windows 11 ARM64'],
    ['macOS · Apple Silicon · DMG', 'macOS-arm64.dmg', 'macOS 14+'],
    ['macOS · Intel · DMG', 'macOS-amd64.dmg', 'macOS 14+'],
    ['Ubuntu · Snap Store', 'snap-store', 'Linux · AMD64 / ARM64', 'https://snapcraft.io/zyl-archiver'],
    ['Linux x86-64 · DEB', 'linux-amd64.deb', 'Ubuntu 26.04 LTS'],
    ['Linux ARM64 · DEB', 'linux-arm64.deb', 'Ubuntu 26.04 LTS'],
  ];
  let copyTimer;
  $('copy-snap').onclick = async event => {
    const button = event.currentTarget;
    const command = $('snap-command');
    try {
      await navigator.clipboard.writeText(command.textContent);
      button.classList.add('copied');
      clearTimeout(copyTimer);
      copyTimer = setTimeout(() => button.classList.remove('copied'), 1600);
    } catch {
      // При запрете буфера обмена оставляем команду выделенной для ручного копирования.
      const range = document.createRange();
      range.selectNodeContents(command);
      const selection = window.getSelection();
      selection.removeAllRanges();
      selection.addRange(range);
    }
  };
  const languageKey='zyl.site.language';
  const reduced=matchMedia('(prefers-reduced-motion: reduce)');
  function supportedLanguage(tag){
    const base=tag?.toLowerCase().split('-')[0];
    return Object.hasOwn(flightCopy,base)?base:null;
  }
  function initialLanguage(){
    const linked=supportedLanguage(new URLSearchParams(location.search).get('lang'));
    if(linked)return linked;
    let saved;
    try{saved=localStorage.getItem(languageKey);}
    catch(error){console.debug('Language storage unavailable',error);}
    return supportedLanguage(saved) || supportedLanguage(navigator.language) || 'en';
  }
  let lang=initialLanguage(), motion=!reduced.matches, station=0,frame;
  const platform = new URLSearchParams(location.search).get('platform');
  let linux = platform === 'linux' || (!platform && /Linux/.test(navigator.platform) && !/Android/.test(navigator.userAgent));
  let mac = platform === 'macos' || (!platform &&
    /Mac/.test(navigator.platform) && navigator.maxTouchPoints < 2);
  const platformGroups = [$('speed-systems'), $('feature-systems')];
  function syncPlatform() {
    for (const group of platformGroups) {
      [...group.children].forEach((button, i) => button.setAttribute('aria-pressed', String(i === (linux && group === $('feature-systems') ? 2 : Number(mac)))));
    }
  }
  for (const group of platformGroups) {
    [...group.children].forEach((button, i) => {
      button.onclick = () => {
        stop();
        const oldEnd = end;
        linux = i === 2;
        mac = i === 1;
        const url = new URL(location.href);
        url.searchParams.set('platform', linux ? 'linux' : mac ? 'macos' : 'windows');
        history.replaceState(history.state, '', url);
        syncPlatform();
        speed.update(lang, mac, linux);
        syncRoute();
        if (oldEnd !== end) {
          // Первый слайд macOS добавляет одну остановку перед обычными функциями.
          const target = step > firstSlide ? step + end - oldEnd : step;
          scrollTo(0, extent() * target / end);
        }
        render();
      };
    });
  }
  syncPlatform();
  const firstSlide = scenes.indexOf($('features'));
  let end = 0;
  function syncRoute() {
    end = firstSlide + gallery.lengthFor(mac, linux);
    $('route').style.height = (100 + end * 80) + (CSS.supports('height','1svh') ? 'svh' : 'vh');
  }
  let step = 0;
  syncRoute();
  // Ethnologue 2026: суммарное число носителей и говорящих на втором языке.
  const languageNames = {
    en:'English', zh:'简体中文', es:'Español', fr:'Français', pt:'Português',
    ru:'Русский', de:'Deutsch', ja:'日本語', ko:'한국어', it:'Italiano', kk:'Қазақша'
  };
  for (const [code, name] of Object.entries(languageNames)) {
    const option = new Option(name, code);
    option.lang = code;
    $('locale').add(option);
  }
  const extent=()=>Math.max(1,document.documentElement.scrollHeight-innerHeight);
  function controls(){
    [...$('stations').children].forEach((b,i)=>{if(i===station)b.setAttribute('aria-current','step');else b.removeAttribute('aria-current');});
  }
  function render(){
    const progress = Math.max(0, Math.min(end, scrollY / extent() * end));
    step = Math.round(progress);
    // На участке галереи камера остаётся в одной плоскости.
    const pos = Math.min(progress, firstSlide) + Math.max(0, progress - (end - 1));
    gallery.show(Math.max(0, Math.min(end - firstSlide - 1, step - firstSlide)), lang, Math.round(pos) === firstSlide, linux ? 'linux' : mac ? 'macos' : 'windows');
    lightfield.travel(pos);
    for(const [i,scene] of scenes.entries()){
      const distance=i-pos, depth=Math.sign(distance)*Math.max(0,Math.abs(distance)-.09);
      const opacity=motion?Math.max(0,1-Math.abs(depth)*(distance<0?2.5:1.45)):Number(i===Math.round(pos));
      scene.style.visibility=opacity?'visible':'hidden';scene.style.opacity=opacity;
      scene.style.transform=motion?'translateZ('+(-depth*(depth>0?1950:900))+'px)':'none';
      scene.inert=i!==Math.round(pos);
    }
    if(station!==Math.round(pos)){station=Math.round(pos);controls();}
  }
  function stop(){cancelAnimationFrame(frame);controls();}
  function fly(i){
    const from=scrollY,start=performance.now();
    const duration = step >= firstSlide && step < end && i >= firstSlide && i < end ? 340 : 1100;
    function move(now){
      const t=motion?Math.min(1,(now-start)/duration):1;
      scrollTo(0,from+(extent()*i/end-from)*t*t*(3-2*t));render();
      if(t<1)frame=requestAnimationFrame(move);else stop();
    }
    frame=requestAnimationFrame(move);
  }
  function visit(i){stop();fly(Math.min(end,Math.max(0,i)));}
  function translate(){
    const c=flightCopy[lang];document.documentElement.lang=lang;$('locale').value=lang;
    document.title = 'Zyl · ' + c.stops[0];
    for (const group of platformGroups) {
      group.setAttribute('role', 'group');
      group.setAttribute('aria-label', c.os);
    }
    render();
    document.querySelectorAll('[data-copy]').forEach(el=>el.textContent=c[el.dataset.copy]);
    $('speed-next').textContent = c.stops[firstSlide];
    speed.update(lang, mac, linux);
    refreshBenchmark();
    const copyLabel = {en:'Copy command',ru:'Скопировать команду',kk:'Пәрменді көшіру',de:'Befehl kopieren',es:'Copiar comando',fr:'Copier la commande',it:'Copia comando',pt:'Copiar comando',zh:'复制命令',ja:'コマンドをコピー',ko:'명령어 복사'};
    $('copy-snap').title = copyLabel[lang];
    $('copy-snap').setAttribute('aria-label', copyLabel[lang]);
    $('store-badge-image').src = 'assets/store-' + (['ru','kk'].includes(lang) ? lang : 'en') + '.svg';
    $('package').setAttribute('aria-label',c.os);updatePackage();
    c.stops.forEach((name,i)=>{
      let button=$('stations').children[i];
      if(!button){button=document.createElement('button');button.append(document.createElement('span'));button.onclick=()=>visit(i > firstSlide ? end : i);$('stations').append(button);}
      button.firstChild.textContent=name;button.setAttribute('aria-label',name);
    });
    controls();
  }
  function refreshBenchmark(){
    updateBenchmark(lang,flightCopy[lang]);
  }
  function setMotion(value){motion=value;lightfield.motion(value);render();}
  packages.forEach(([name,file])=>$('package').add(new Option(name,file)));
  const packageField = $('package');
  const placeholder = new Option('', '');
  placeholder.disabled = true;
  packageField.prepend(placeholder);
  packageField.value = '';
  detectDownload(navigator).then(file => {
    if (file && !packageField.value) {
      packageField.value = file;
      updatePackage();
    }
  });
  function updatePackage(){
    const c = flightCopy[lang];
    placeholder.text = c.chooseBuild;
    const selected = packages.find(([, file]) => file === packageField.value);
    const download = $('download');
    const opensStore = Boolean(selected?.[3]);
    download.classList.toggle('opens-store', opensStore);
    download.querySelector('span').textContent = opensStore ? c.open : c.download;
    download.querySelector('i').textContent = opensStore ? '↗' : '↓';
    if (!selected) {
      $('compatibility').textContent = '';
      download.removeAttribute('href');
      download.setAttribute('aria-disabled', 'true');
      return;
    }
    download.removeAttribute('aria-disabled');
    $('compatibility').textContent = c.supported + ' · ' + selected[2];
    const version = '2.0.0';
    download.href = selected[3] ?? `https://github.com/andqaz/Zyl/releases/download/v${version}/Zyl-${version}-${selected[1]}`;
  }
  // Выпадающий список находится в верхнем слое браузера, а сцена использует
  // перспективу. Координаты поля снимаем в системе координат окна.
  function positionPicker(field){
    const bounds=field.getBoundingClientRect();
    field.style.setProperty('--picker-bottom',bounds.bottom+'px');
    field.style.setProperty('--picker-left',bounds.left+'px');
    field.style.setProperty('--picker-width',bounds.width+'px');
  }
  const pickers=document.querySelectorAll('.select-wrap select');
  for(const field of pickers){
    for(const event of ['pointerdown','focus','keydown']){
      field.addEventListener(event,()=>positionPicker(field));
    }
  }
  window.addEventListener('resize',()=>pickers.forEach(positionPicker));
  $('benchmark-case').onchange=refreshBenchmark;
  $('package').onchange=updatePackage;$('home').onclick=()=>visit(0);
  $('locale').onchange=()=>{
    lang=$('locale').value.toLowerCase();
    translate();
    try{localStorage.setItem(languageKey,lang);}
    catch(error){console.debug('Language preference could not be saved',error);}
    const url=new URL(location.href);
    if(url.searchParams.has('lang')){
      url.searchParams.set('lang',lang);
      history.replaceState(history.state,'',url);
    }
  };
  reduced.addEventListener('change',e=>setMotion(!e.matches));
  window.addEventListener('scroll',render,{passive:true});window.addEventListener('resize',render);
  for(const type of ['wheel','touchstart','pointerdown'])window.addEventListener(type,e=>{stop();},{passive:true});
  window.addEventListener('keydown',e=>{
    if($('measurements').open||e.target.closest('select')||e.altKey||e.ctrlKey||e.metaKey)return;
    const dest={ArrowRight:step+1,ArrowLeft:step-1,PageDown:step+1,PageUp:step-1,Home:0,End:end}[e.key];
    if(dest!==undefined){e.preventDefault();visit(dest);}else if(['Escape','ArrowUp','ArrowDown'].includes(e.key))stop();
  });
  document.addEventListener('visibilitychange',()=>{if(document.hidden)stop();});
  scenes.forEach((scene, index) => {
    const next = scene.querySelector('.flight-next');
    if (next) next.onclick = () => visit(index + 1);
  });
  gallery.connect(index => visit(firstSlide + index));
  translate();setMotion(motion);
  const section = new URLSearchParams(location.search).get('section');
  if (section === 'features' || section === 'speed') {
    scrollTo(0, extent() * (section === 'speed' ? 1 : firstSlide) / end);
    render();
  }
})();
