/* Подписи сравнения ZIP. Время и отношение скоростей подставляются из результатов замеров. */
const speedCopy = {
  "ru": {
    "files": "2 000 файлов",
    "time": "за @",
    "extract": "В нашем тесте Zyl распаковал ZIP в # раза быстрее, чем 7-Zip.",
    "create": "В нашем тесте Zyl создал ZIP-архив в # раза быстрее, чем 7-Zip.",
    "unzip": "Распаковать ZIP",
    "zip": "Создать ZIP",
    "legend": "Чем короче полоса, тем быстрее",
    "conditions": "Один ПК с Windows · 24 логических процессора · медиана 6 запусков",
    "more": "Все замеры",
    "close": "Закрыть"
  },
  "en": {
    "files": "2,000 files",
    "time": "in @",
    "extract": "In our test, Zyl extracted the same ZIP #× faster than 7-Zip.",
    "create": "In our test, Zyl zipped the same files #× faster than 7-Zip.",
    "unzip": "Extract ZIP",
    "zip": "Create ZIP",
    "legend": "Less time is better",
    "conditions": "One Windows PC · 24 logical processors · median of 6 runs",
    "more": "All benchmarks",
    "close": "Close"
  },
  "kk": {
    "files": "2 000 файл",
    "time": "@ ішінде",
    "extract": "Сынақта Zyl бір ZIP архивін 7-Zip бағдарламасына қарағанда # есе жылдам ашты.",
    "create": "Сынақта Zyl бірдей файлдарды ZIP архивіне 7-Zip бағдарламасына қарағанда # есе жылдам жинады.",
    "unzip": "ZIP ашу",
    "zip": "ZIP жасау",
    "legend": "Уақыт аз болған сайын жылдамырақ",
    "conditions": "Бір Windows компьютері · 24 логикалық процессор · 6 өлшемнің медианасы",
    "more": "Барлық өлшемдер",
    "close": "Жабу"
  },
  "de": {
    "files": "2.000 Dateien",
    "time": "in @",
    "extract": "Im Test entpackte Zyl dieselbe ZIP-Datei #‑mal so schnell wie 7-Zip.",
    "create": "Im Test packte Zyl dieselben Dateien #‑mal so schnell in ein ZIP-Archiv wie 7-Zip.",
    "unzip": "ZIP entpacken",
    "zip": "ZIP erstellen",
    "legend": "Weniger Zeit ist besser",
    "conditions": "Ein Windows-PC · 24 logische Prozessoren · Median aus 6 Durchläufen",
    "more": "Alle Tests",
    "close": "Schließen"
  },
  "es": {
    "files": "2000 archivos",
    "time": "en @",
    "extract": "En nuestra prueba, Zyl extrajo el mismo ZIP # veces más rápido que 7-Zip.",
    "create": "En nuestra prueba, Zyl comprimió los mismos archivos en ZIP # veces más rápido que 7-Zip.",
    "unzip": "Extraer ZIP",
    "zip": "Crear ZIP",
    "legend": "Menos tiempo es mejor",
    "conditions": "Un PC con Windows · 24 procesadores lógicos · mediana de 6 pruebas",
    "more": "Todas las pruebas",
    "close": "Cerrar"
  },
  "fr": {
    "files": "2 000 fichiers",
    "time": "en @",
    "extract": "Lors de notre test, Zyl a extrait le même ZIP # fois plus vite que 7-Zip.",
    "create": "Lors de notre test, Zyl a compressé les mêmes fichiers en ZIP # fois plus vite que 7-Zip.",
    "unzip": "Extraire un ZIP",
    "zip": "Créer un ZIP",
    "legend": "Plus le temps est court, mieux c’est",
    "conditions": "Un PC Windows · 24 processeurs logiques · médiane de 6 essais",
    "more": "Tous les tests",
    "close": "Fermer"
  },
  "it": {
    "files": "2.000 file",
    "time": "in @",
    "extract": "Nel nostro test Zyl ha estratto lo stesso ZIP # volte più velocemente di 7-Zip.",
    "create": "Nel nostro test Zyl ha compresso gli stessi file in ZIP # volte più velocemente di 7-Zip.",
    "unzip": "Estrai ZIP",
    "zip": "Crea ZIP",
    "legend": "Meno tempo è meglio",
    "conditions": "Un PC Windows · 24 processori logici · mediana di 6 prove",
    "more": "Tutti i test",
    "close": "Chiudi"
  },
  "pt": {
    "files": "2.000 arquivos",
    "time": "em @",
    "extract": "No nosso teste, o Zyl extraiu o mesmo ZIP # vezes mais rápido que o 7-Zip.",
    "create": "No nosso teste, o Zyl compactou os mesmos arquivos em ZIP # vezes mais rápido que o 7-Zip.",
    "unzip": "Extrair ZIP",
    "zip": "Criar ZIP",
    "legend": "Quanto menos tempo, melhor",
    "conditions": "Um PC com Windows · 24 processadores lógicos · mediana de 6 testes",
    "more": "Todos os testes",
    "close": "Fechar"
  },
  "zh": {
    "files": "2,000 个文件",
    "time": "仅需 @",
    "extract": "在我们的测试中，Zyl 解压同一个 ZIP 的速度是 7-Zip 的 # 倍。",
    "create": "在我们的测试中，Zyl 将相同文件压缩成 ZIP 的速度是 7-Zip 的 # 倍。",
    "unzip": "解压 ZIP",
    "zip": "创建 ZIP",
    "legend": "用时越短越快",
    "conditions": "同一台 Windows 电脑 · 24 个逻辑处理器 · 6 次测试的中位数",
    "more": "全部测试",
    "close": "关闭"
  },
  "ja": {
    "files": "2,000 ファイル",
    "time": "わずか @",
    "extract": "同じ ZIP を展開したテストで、Zyl は 7-Zip の # 倍の速度を記録しました。",
    "create": "同じファイルを ZIP に圧縮したテストで、Zyl は 7-Zip の # 倍の速度を記録しました。",
    "unzip": "ZIP を展開",
    "zip": "ZIP を作成",
    "legend": "所要時間が短いほど高速です",
    "conditions": "同じ Windows PC · 論理プロセッサ 24 個 · 6 回の中央値",
    "more": "すべての結果",
    "close": "閉じる"
  },
  "ko": {
    "files": "파일 2,000개",
    "time": "단 @",
    "extract": "같은 ZIP 파일을 압축 해제한 테스트에서 Zyl은 7-Zip보다 #배 빨랐습니다.",
    "create": "같은 파일을 ZIP으로 압축한 테스트에서 Zyl은 7-Zip보다 #배 빨랐습니다.",
    "unzip": "ZIP 압축 해제",
    "zip": "ZIP 만들기",
    "legend": "시간이 짧을수록 빠릅니다",
    "conditions": "동일한 Windows PC · 논리 프로세서 24개 · 6회 측정 중앙값",
    "more": "모든 테스트",
    "close": "닫기"
  }
};

const macSpeedCopy = {
  "ru": {
    "claim": "В нашем тесте на @ у Zyl ушло на % меньше времени, чем у Archive Utility.",
    "actions": [
      "распаковку ZIP",
      "создание ZIP",
      "распаковку 7z"
    ],
    "method": "Медиана 3 запусков. Для Zyl измеряли запуск ядра, для Archive Utility — приложения целиком."
  },
  "en": {
    "claim": "Zyl took % less time to @ than Archive Utility in this test.",
    "actions": [
      "extract a ZIP",
      "create a ZIP",
      "extract a 7z archive"
    ],
    "method": "Median of 3 runs. Timing includes engine startup for Zyl and full app launch for Archive Utility."
  },
  "kk": {
    "claim": "Сынақта Zyl @ Archive Utility-ге қарағанда % аз уақыт жұмсады.",
    "actions": [
      "ZIP архивін ашуға",
      "ZIP архивін жасауға",
      "7z архивін ашуға"
    ],
    "method": "3 іске қосудың медианасы. Zyl ядросының және Archive Utility қолданбасының толық іске қосылу уақыты есепке алынды."
  },
  "de": {
    "claim": "Zyl benötigte in diesem Test % weniger Zeit als Archive Utility, um @.",
    "actions": [
      "eine ZIP-Datei zu entpacken",
      "eine ZIP-Datei zu erstellen",
      "ein 7z-Archiv zu entpacken"
    ],
    "method": "Median aus 3 Läufen. Inklusive Start der Zyl-Engine bzw. der gesamten App Archive Utility."
  },
  "es": {
    "claim": "En esta prueba, Zyl tardó un % menos que Archive Utility en @.",
    "actions": [
      "extraer un ZIP",
      "crear un ZIP",
      "extraer un archivo 7z"
    ],
    "method": "Mediana de 3 ejecuciones. Se incluye el inicio del motor de Zyl y de la aplicación completa Archive Utility."
  },
  "fr": {
    "claim": "Dans ce test, Zyl a mis % de temps en moins qu’Archive Utility pour @.",
    "actions": [
      "extraire un ZIP",
      "créer un ZIP",
      "extraire une archive 7z"
    ],
    "method": "Médiane de 3 essais. Démarrage du moteur Zyl et lancement complet d’Archive Utility compris."
  },
  "it": {
    "claim": "In questo test Zyl ha impiegato il % di tempo in meno rispetto ad Archive Utility per @.",
    "actions": [
      "estrarre uno ZIP",
      "creare uno ZIP",
      "estrarre un archivio 7z"
    ],
    "method": "Mediana di 3 prove. Include l’avvio del motore Zyl e dell’intera app Archive Utility."
  },
  "pt": {
    "claim": "Neste teste, o Zyl levou % menos tempo que o Archive Utility para @.",
    "actions": [
      "extrair um ZIP",
      "criar um ZIP",
      "extrair um arquivo 7z"
    ],
    "method": "Mediana de 3 execuções. Inclui a inicialização do mecanismo do Zyl e do aplicativo Archive Utility completo."
  },
  "zh": {
    "claim": "在本次测试中，Zyl @所用时间比 Archive Utility 少 %。",
    "actions": [
      "解压 ZIP",
      "创建 ZIP",
      "解压 7z"
    ],
    "method": "3 次测试的中位数。计时包括 Zyl 引擎启动和 Archive Utility 整个应用的启动。"
  },
  "ja": {
    "claim": "今回のテストで、Zyl の@にかかった時間は Archive Utility より % 短くなりました。",
    "actions": [
      "ZIP の展開",
      "ZIP の作成",
      "7z の展開"
    ],
    "method": "3 回の中央値。Zyl はエンジンの起動、Archive Utility はアプリ全体の起動を含みます。"
  },
  "ko": {
    "claim": "이번 테스트에서 Zyl의 @ 시간은 Archive Utility보다 % 짧았습니다.",
    "actions": [
      "ZIP 압축 해제",
      "ZIP 생성",
      "7z 압축 해제"
    ],
    "method": "3회 실행의 중앙값입니다. Zyl 엔진과 Archive Utility 전체 앱의 시작 시간을 포함합니다."
  }
};

// Подписи экспериментального формата. Процент экономии времени вычисляется по замеру.
const zylSpeedCopy = {
  "ru": {
    "stage": "В разработке",
    "create": "В нашем тесте упаковка в ZYL заняла на % меньше времени, чем в 7z Solid. Архив получился чуть меньше.",
    "extract": "Распаковка заняла на % меньше времени, чем у 7z Solid. Индекс ZYL позволяет извлекать файлы по отдельности.",
    "archive": "Архив",
    "peak": "Пик памяти",
    "run": "1 запуск"
  },
  "en": {
    "stage": "Experimental format",
    "create": "In our test, creating a .zyl archive took % less time than 7z Solid and produced a slightly smaller file.",
    "extract": "Extraction took % less time than 7z Solid. The ZYL index also lets you retrieve individual files directly.",
    "archive": "Archive",
    "peak": "Peak RAM",
    "run": "1 run"
  },
  "kk": {
    "stage": "Сынақтағы формат",
    "create": ".zyl архивін жасауға 7z Solid-пен салыстырғанда % аз уақыт кетті. Архив те сәл кішірек болды.",
    "extract": "Архивті ашуға 7z Solid-пен салыстырғанда % аз уақыт кетті. ZYL индексі жеке файлды бірден алуға мүмкіндік береді.",
    "archive": "Архив",
    "peak": "Ең көп жад",
    "run": "1 сынақ"
  },
  "de": {
    "stage": "Experimentelles Format",
    "create": "In unserem Test dauerte das Erstellen eines .zyl-Archivs % kürzer als mit 7z Solid. Die Datei war etwas kleiner.",
    "extract": "Das Entpacken dauerte % kürzer als mit 7z Solid. Mit dem ZYL-Index lassen sich einzelne Dateien direkt abrufen.",
    "archive": "Archiv",
    "peak": "RAM-Spitze",
    "run": "1 Durchlauf"
  },
  "es": {
    "stage": "Formato experimental",
    "create": "En nuestra prueba, crear un archivo .zyl llevó un % menos de tiempo que con 7z Solid y ocupó algo menos de espacio.",
    "extract": "La extracción tardó un % menos que con 7z Solid. El índice ZYL permite acceder a archivos individuales.",
    "archive": "Archivo",
    "peak": "RAM máxima",
    "run": "1 prueba"
  },
  "fr": {
    "stage": "Format expérimental",
    "create": "Dans notre test, créer une archive .zyl a pris % de temps en moins qu’avec 7z Solid. Le fichier était un peu plus petit.",
    "extract": "L’extraction a pris % de temps en moins qu’avec 7z Solid. L’index ZYL donne un accès direct à chaque fichier.",
    "archive": "Archive",
    "peak": "Pic RAM",
    "run": "1 essai"
  },
  "it": {
    "stage": "Formato sperimentale",
    "create": "Nel test, creare un archivio .zyl ha richiesto il % di tempo in meno rispetto a 7z Solid. Il file era leggermente più piccolo.",
    "extract": "L’estrazione ha richiesto il % di tempo in meno rispetto a 7z Solid. L’indice ZYL dà accesso diretto ai singoli file.",
    "archive": "Archivio",
    "peak": "Picco RAM",
    "run": "1 prova"
  },
  "pt": {
    "stage": "Formato experimental",
    "create": "No teste, criar um arquivo .zyl levou % menos tempo que com 7z Solid. O arquivo ficou um pouco menor.",
    "extract": "A extração levou % menos tempo que com 7z Solid. O índice ZYL oferece acesso direto a arquivos individuais.",
    "archive": "Arquivo",
    "peak": "Pico de RAM",
    "run": "1 teste"
  },
  "zh": {
    "stage": "实验性格式",
    "create": "在我们的测试中，创建 .zyl 压缩包比使用 7z 固实压缩少用 % 的时间，文件也略小。",
    "extract": "解压用时比 7z 固实压缩少 %。通过 ZYL 索引可直接提取单个文件。",
    "archive": "压缩包",
    "peak": "峰值内存",
    "run": "单次测试"
  },
  "ja": {
    "stage": "実験的な形式",
    "create": "今回のテストでは .zyl の作成時間が 7z ソリッド圧縮より % 短く、ファイルも少し小さくなりました。",
    "extract": "展開時間は 7z ソリッド圧縮より % 短くなりました。ZYL の索引で個別のファイルを直接取り出せます。",
    "archive": "サイズ",
    "peak": "最大メモリ",
    "run": "測定 1 回"
  },
  "ko": {
    "stage": "실험적 형식",
    "create": "테스트에서 .zyl 압축은 7z 솔리드 압축보다 시간이 % 적게 걸렸고 파일 크기도 조금 작았습니다.",
    "extract": "압축 해제 시간이 7z 솔리드보다 % 짧았습니다. ZYL 색인으로 개별 파일을 바로 추출할 수 있습니다.",
    "archive": "크기",
    "peak": "최대 메모리",
    "run": "1회 측정"
  }
};
