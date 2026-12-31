#ifndef MyAppVersion
  #define MyAppVersion "0.5.1"
#endif

[Setup]
AppId={{8D4F62E1-3C7A-4E9B-9F21-7D2C5E8A1B04}
AppName=Desk2XR Host
AppVersion={#MyAppVersion}
AppVerName=Desk2XR Host {#MyAppVersion}
AppPublisher=Torch-Katsuragi
AppPublisherURL=https://github.com/Torch-Katsuragi/desk2xr
AppSupportURL=https://github.com/Torch-Katsuragi/desk2xr/issues
AppUpdatesURL=https://github.com/Torch-Katsuragi/desk2xr/releases
DefaultDirName={autopf}\Desk2XR Host
DefaultGroupName=Desk2XR Host
AllowNoIcons=yes
LicenseFile=..\..\LICENSE
OutputDir=..\..\dist
OutputBaseFilename=Desk2XR-Host-Setup-v{#MyAppVersion}
SetupIconFile=..\res\desk2xr.ico
UninstallDisplayIcon={app}\desk2xr-host.exe
UninstallDisplayName=Desk2XR Host
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ChangesAssociations=yes
ArchitecturesAllowed=x64compatible arm64
ArchitecturesInstallIn64BitMode=x64compatible arm64
CloseApplications=yes
RestartApplications=no
VersionInfoVersion={#MyAppVersion}.0
VersionInfoCompany=Torch-Katsuragi
VersionInfoDescription=Desk2XR Host Setup
VersionInfoProductName=Desk2XR Host
VersionInfoProductVersion={#MyAppVersion}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "chinesesimplified"; MessagesFile: "compiler:Default.isl,languages\ChineseSimplified.isl"
Name: "chinesetraditional"; MessagesFile: "compiler:Default.isl,languages\ChineseTraditional.isl"
Name: "korean"; MessagesFile: "compiler:Languages\Korean.isl"
Name: "german"; MessagesFile: "compiler:Languages\German.isl"
Name: "french"; MessagesFile: "compiler:Languages\French.isl"
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "italian"; MessagesFile: "compiler:Languages\Italian.isl"
Name: "portuguese"; MessagesFile: "compiler:Languages\Portuguese.isl"
Name: "dutch"; MessagesFile: "compiler:Languages\Dutch.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "ukrainian"; MessagesFile: "compiler:Languages\Ukrainian.isl"
Name: "polish"; MessagesFile: "compiler:Languages\Polish.isl"
Name: "czech"; MessagesFile: "compiler:Languages\Czech.isl"
Name: "slovak"; MessagesFile: "compiler:Languages\Slovak.isl"
Name: "hungarian"; MessagesFile: "compiler:Languages\Hungarian.isl"
Name: "romanian"; MessagesFile: "compiler:Default.isl,languages\Romanian.isl"
Name: "bulgarian"; MessagesFile: "compiler:Languages\Bulgarian.isl"
Name: "croatian"; MessagesFile: "compiler:Default.isl,languages\Croatian.isl"
Name: "slovenian"; MessagesFile: "compiler:Languages\Slovenian.isl"
Name: "greek"; MessagesFile: "compiler:Default.isl,languages\Greek.isl"
Name: "swedish"; MessagesFile: "compiler:Languages\Swedish.isl"
Name: "danish"; MessagesFile: "compiler:Languages\Danish.isl"
Name: "finnish"; MessagesFile: "compiler:Languages\Finnish.isl"
Name: "norwegian"; MessagesFile: "compiler:Languages\Norwegian.isl"
Name: "estonian"; MessagesFile: "compiler:Default.isl,languages\Estonian.isl"
Name: "lithuanian"; MessagesFile: "compiler:Default.isl,languages\Lithuanian.isl"
Name: "latvian"; MessagesFile: "compiler:Default.isl,languages\Latvian.isl"
Name: "turkish"; MessagesFile: "compiler:Languages\Turkish.isl"
Name: "arabic"; MessagesFile: "compiler:Languages\Arabic.isl"
Name: "hindi"; MessagesFile: "compiler:Default.isl,languages\Hindi.isl"
Name: "thai"; MessagesFile: "compiler:Languages\Thai.isl"
Name: "vietnamese"; MessagesFile: "compiler:Default.isl,languages\Vietnamese.isl"
Name: "indonesian"; MessagesFile: "compiler:Default.isl,languages\Indonesian.isl"

[CustomMessages]
english.TaskAutoStart=Start automatically when Windows starts (Recommended)
english.TaskFirewall=Allow Desk2XR ports (TCP 49152 / UDP 49153) in Windows Firewall
english.TaskInstallVdd=Also install Virtual Display Driver (MttVDD) for virtual screens & AR-Only mode
english.TaskInstallVigem=Also install ViGEmBus driver (v1.22.0) for Bluetooth gamepad passthrough
english.GroupNetwork=Network:
english.GroupVirtualDisplay=Virtual Display:
english.GroupGamepad=Gamepad Support:
english.StatusInstallVdd=Setting up Virtual Display Driver (MttVDD)...
english.StatusInstallVigem=Setting up ViGEmBus Gamepad Driver...
japanese.TaskAutoStart=Windows 起動時に自動起動する（推奨）
japanese.TaskFirewall=Windows ファイアウォールで Desk2XR 通信 (TCP 49152 / UDP 49153) を許可する
japanese.TaskInstallVdd=仮想モニタードライバ (MttVDD) もセットアップする（AR専用モード・仮想画面追加用）
japanese.TaskInstallVigem=Bluetoothゲームパッド転送用ドライバ (ViGEmBus v1.22.0) もインストールする
japanese.GroupNetwork=ネットワーク:
japanese.GroupVirtualDisplay=仮想ディスプレイ:
japanese.GroupGamepad=ゲームパッド:
japanese.StatusInstallVdd=仮想モニタードライバ (MttVDD) をセットアップしています...
japanese.StatusInstallVigem=ViGEmBus ゲームパッドドライバをセットアップしています...
chinesesimplified.TaskAutoStart=随 Windows 开机自动启动（推荐）
chinesesimplified.TaskFirewall=在 Windows 防火墙中允许 Desk2XR 端口 (TCP 49152 / UDP 49153)
chinesesimplified.TaskInstallVdd=同时安装虚拟显示器驱动 (MttVDD)（用于虚拟屏和纯 AR 模式）
chinesesimplified.TaskInstallVigem=同时安装 ViGEmBus 驱动 (v1.22.0)（用于蓝牙手柄透传）
chinesesimplified.GroupNetwork=网络:
chinesesimplified.GroupVirtualDisplay=虚拟显示器:
chinesesimplified.GroupGamepad=手柄支持:
chinesesimplified.StatusInstallVdd=正在配置虚拟显示器驱动 (MttVDD)...
chinesesimplified.StatusInstallVigem=正在配置 ViGEmBus 手柄驱动...
chinesetraditional.TaskAutoStart=隨 Windows 開機自動啟動（建議）
chinesetraditional.TaskFirewall=在 Windows 防火牆允許 Desk2XR 連接埠 (TCP 49152 / UDP 49153)
chinesetraditional.TaskInstallVdd=同時安裝虛擬顯示器驅動程式 (MttVDD)（用於虛擬螢幕與純 AR 模式）
chinesetraditional.TaskInstallVigem=同時安裝 ViGEmBus 驅動程式 (v1.22.0)（用於藍牙手把透傳）
chinesetraditional.GroupNetwork=網路:
chinesetraditional.GroupVirtualDisplay=虛擬顯示器:
chinesetraditional.GroupGamepad=手把支援:
chinesetraditional.StatusInstallVdd=正在設定虛擬顯示器驅動程式 (MttVDD)...
chinesetraditional.StatusInstallVigem=正在設定 ViGEmBus 手把驅動程式...
korean.TaskAutoStart=Windows 시작 시 자동 실행 (권장)
korean.TaskFirewall=Windows 방화벽에서 Desk2XR 포트 (TCP 49152 / UDP 49153) 허용
korean.TaskInstallVdd=가상 모니터 드라이버 (MttVDD) 함께 설치 (가상 화면 및 AR 전용 모드)
korean.TaskInstallVigem=블루투스 게임패드용 ViGEmBus 드라이버 (v1.22.0) 함께 설치
korean.GroupNetwork=네트워크:
korean.GroupVirtualDisplay=가상 디스플레이:
korean.GroupGamepad=게임패드:
korean.StatusInstallVdd=가상 모니터 드라이버 (MttVDD) 설정 중...
korean.StatusInstallVigem=ViGEmBus 게임패드 드라이버 설정 중...
german.TaskAutoStart=Automatisch mit Windows starten (Empfohlen)
german.TaskFirewall=Desk2XR-Ports (TCP 49152 / UDP 49153) in der Windows-Firewall erlauben
german.TaskInstallVdd=Auch Virtual Display Driver (MttVDD) für virtuelle Bildschirme & AR-Only installieren
german.TaskInstallVigem=Auch ViGEmBus-Treiber (v1.22.0) für Bluetooth-Gamepad installieren
german.GroupNetwork=Netzwerk:
german.GroupVirtualDisplay=Virtuelles Display:
german.GroupGamepad=Gamepad:
german.StatusInstallVdd=Virtual Display Driver (MttVDD) wird eingerichtet...
german.StatusInstallVigem=ViGEmBus-Gamepad-Treiber wird eingerichtet...
french.TaskAutoStart=Démarrer automatiquement avec Windows (Recommandé)
french.TaskFirewall=Autoriser les ports Desk2XR (TCP 49152 / UDP 49153) dans le pare-feu Windows
french.TaskInstallVdd=Installer aussi Virtual Display Driver (MttVDD) pour écrans virtuels et mode AR seul
french.TaskInstallVigem=Installer aussi le pilote ViGEmBus (v1.22.0) pour manette Bluetooth
french.GroupNetwork=Réseau :
french.GroupVirtualDisplay=Écran virtuel :
french.GroupGamepad=Manette :
french.StatusInstallVdd=Configuration de Virtual Display Driver (MttVDD)...
french.StatusInstallVigem=Configuration du pilote ViGEmBus...
spanish.TaskAutoStart=Iniciar automáticamente con Windows (Recomendado)
spanish.TaskFirewall=Permitir puertos de Desk2XR (TCP 49152 / UDP 49153) en el Firewall de Windows
spanish.TaskInstallVdd=Instalar también Virtual Display Driver (MttVDD) para pantallas virtuales y modo solo AR
spanish.TaskInstallVigem=Instalar también el controlador ViGEmBus (v1.22.0) para mando Bluetooth
spanish.GroupNetwork=Red:
spanish.GroupVirtualDisplay=Pantalla virtual:
spanish.GroupGamepad=Mando:
spanish.StatusInstallVdd=Configurando Virtual Display Driver (MttVDD)...
spanish.StatusInstallVigem=Configurando controlador ViGEmBus...
italian.TaskAutoStart=Avvia automaticamente con Windows (Consigliato)
italian.TaskFirewall=Consenti le porte Desk2XR (TCP 49152 / UDP 49153) in Windows Firewall
italian.TaskInstallVdd=Installa anche Virtual Display Driver (MttVDD) per schermi virtuali e modalità solo AR
italian.TaskInstallVigem=Installa anche il driver ViGEmBus (v1.22.0) per controller Bluetooth
italian.GroupNetwork=Rete:
italian.GroupVirtualDisplay=Schermo virtuale:
italian.GroupGamepad=Gamepad:
italian.StatusInstallVdd=Configurazione di Virtual Display Driver (MttVDD)...
italian.StatusInstallVigem=Configurazione del driver ViGEmBus...
portuguese.TaskAutoStart=Iniciar automaticamente com o Windows (Recomendado)
portuguese.TaskFirewall=Permitir portas do Desk2XR (TCP 49152 / UDP 49153) no Firewall do Windows
portuguese.TaskInstallVdd=Instalar também o Virtual Display Driver (MttVDD) para telas virtuais e modo AR
portuguese.TaskInstallVigem=Instalar também o driver ViGEmBus (v1.22.0) para controle Bluetooth
portuguese.GroupNetwork=Rede:
portuguese.GroupVirtualDisplay=Monitor virtual:
portuguese.GroupGamepad=Gamepad:
portuguese.StatusInstallVdd=Configurando Virtual Display Driver (MttVDD)...
portuguese.StatusInstallVigem=Configurando driver ViGEmBus...
dutch.TaskAutoStart=Automatisch starten met Windows (Aanbevolen)
dutch.TaskFirewall=Desk2XR-poorten (TCP 49152 / UDP 49153) toestaan in Windows Firewall
dutch.TaskInstallVdd=Ook Virtual Display Driver (MttVDD) installeren voor virtuele schermen & AR-modus
dutch.TaskInstallVigem=Ook ViGEmBus-stuurprogramma (v1.22.0) installeren voor Bluetooth-gamepad
dutch.GroupNetwork=Netwerk:
dutch.GroupVirtualDisplay=Virtueel scherm:
dutch.GroupGamepad=Gamepad:
dutch.StatusInstallVdd=Virtual Display Driver (MttVDD) instellen...
dutch.StatusInstallVigem=ViGEmBus-gamepadstuurprogramma instellen...
russian.TaskAutoStart=Запускать автоматически вместе с Windows (Рекомендуется)
russian.TaskFirewall=Разрешить порты Desk2XR (TCP 49152 / UDP 49153) в брандмауэре Windows
russian.TaskInstallVdd=Также установить Virtual Display Driver (MttVDD) для виртуальных экранов и режима AR
russian.TaskInstallVigem=Также установить драйвер ViGEmBus (v1.22.0) для Bluetooth-геймпада
russian.GroupNetwork=Сеть:
russian.GroupVirtualDisplay=Виртуальный экран:
russian.GroupGamepad=Геймпад:
russian.StatusInstallVdd=Настройка Virtual Display Driver (MttVDD)...
russian.StatusInstallVigem=Настройка драйвера ViGEmBus...
ukrainian.TaskAutoStart=Запускати автоматично з Windows (Рекомендовано)
ukrainian.TaskFirewall=Дозволити порти Desk2XR (TCP 49152 / UDP 49153) у брандмауері Windows
ukrainian.TaskInstallVdd=Також встановити Virtual Display Driver (MttVDD) для віртуальних екранів і режиму AR
ukrainian.TaskInstallVigem=Також встановити драйвер ViGEmBus (v1.22.0) для Bluetooth-геймпада
ukrainian.GroupNetwork=Мережа:
ukrainian.GroupVirtualDisplay=Віртуальний екран:
ukrainian.GroupGamepad=Геймпад:
ukrainian.StatusInstallVdd=Налаштування Virtual Display Driver (MttVDD)...
ukrainian.StatusInstallVigem=Налаштування драйвера ViGEmBus...
polish.TaskAutoStart=Uruchamiaj automatycznie z systemem Windows (Zalecane)
polish.TaskFirewall=Zezwól na porty Desk2XR (TCP 49152 / UDP 49153) w zaporze Windows
polish.TaskInstallVdd=Zainstaluj także Virtual Display Driver (MttVDD) dla ekranów wirtualnych i trybu AR
polish.TaskInstallVigem=Zainstaluj także sterownik ViGEmBus (v1.22.0) dla gamepada Bluetooth
polish.GroupNetwork=Sieć:
polish.GroupVirtualDisplay=Ekran wirtualny:
polish.GroupGamepad=Gamepad:
polish.StatusInstallVdd=Konfigurowanie Virtual Display Driver (MttVDD)...
polish.StatusInstallVigem=Konfigurowanie sterownika ViGEmBus...
czech.TaskAutoStart=Spouštět automaticky s Windows (Doporučeno)
czech.TaskFirewall=Povolit porty Desk2XR (TCP 49152 / UDP 49153) v bráně Windows Firewall
czech.TaskInstallVdd=Nainstalovat také Virtual Display Driver (MttVDD) pro virtuální obrazovky a režim AR
czech.TaskInstallVigem=Nainstalovat také ovladač ViGEmBus (v1.22.0) pro Bluetooth gamepad
czech.GroupNetwork=Síť:
czech.GroupVirtualDisplay=Virtuální displej:
czech.GroupGamepad=Gamepad:
czech.StatusInstallVdd=Nastavování Virtual Display Driver (MttVDD)...
czech.StatusInstallVigem=Nastavování ovladače ViGEmBus...
slovak.TaskAutoStart=Spúšťať automaticky s Windows (Odporúčané)
slovak.TaskFirewall=Povoliť porty Desk2XR (TCP 49152 / UDP 49153) vo firewalle Windows
slovak.TaskInstallVdd=Nainštalovať aj Virtual Display Driver (MttVDD) pre virtuálne obrazovky a režim AR
slovak.TaskInstallVigem=Nainštalovať aj ovládač ViGEmBus (v1.22.0) pre Bluetooth gamepad
slovak.GroupNetwork=Sieť:
slovak.GroupVirtualDisplay=Virtuálny displej:
slovak.GroupGamepad=Gamepad:
slovak.StatusInstallVdd=Nastavovanie Virtual Display Driver (MttVDD)...
slovak.StatusInstallVigem=Nastavovanie ovládača ViGEmBus...
hungarian.TaskAutoStart=Automatikus indítás Windows-szal (Ajánlott)
hungarian.TaskFirewall=Desk2XR portok (TCP 49152 / UDP 49153) engedélyezése a Windows tűzfalban
hungarian.TaskInstallVdd=Virtual Display Driver (MttVDD) telepítése virtuális kijelzőkhöz és AR módhoz
hungarian.TaskInstallVigem=ViGEmBus illesztőprogram (v1.22.0) telepítése Bluetooth kontrollerhez
hungarian.GroupNetwork=Hálózat:
hungarian.GroupVirtualDisplay=Virtuális kijelző:
hungarian.GroupGamepad=Gamepad:
hungarian.StatusInstallVdd=Virtual Display Driver (MttVDD) beállítása...
hungarian.StatusInstallVigem=ViGEmBus gamepad-illesztő beállítása...
romanian.TaskAutoStart=Pornește automat odată cu Windows (Recomandat)
romanian.TaskFirewall=Permite porturile Desk2XR (TCP 49152 / UDP 49153) în Firewall Windows
romanian.TaskInstallVdd=Instalează și Virtual Display Driver (MttVDD) pentru ecrane virtuale și modul AR
romanian.TaskInstallVigem=Instalează și driverul ViGEmBus (v1.22.0) pentru gamepad Bluetooth
romanian.GroupNetwork=Rețea:
romanian.GroupVirtualDisplay=Afișaj virtual:
romanian.GroupGamepad=Gamepad:
romanian.StatusInstallVdd=Se configurează Virtual Display Driver (MttVDD)...
romanian.StatusInstallVigem=Se configurează driverul ViGEmBus...
bulgarian.TaskAutoStart=Стартирай автоматично с Windows (Препоръчително)
bulgarian.TaskFirewall=Разреши портовете Desk2XR (TCP 49152 / UDP 49153) в защитната стена на Windows
bulgarian.TaskInstallVdd=Инсталирай и Virtual Display Driver (MttVDD) за виртуални екрани и режим AR
bulgarian.TaskInstallVigem=Инсталирай и драйвера ViGEmBus (v1.22.0) за Bluetooth геймпад
bulgarian.GroupNetwork=Мрежа:
bulgarian.GroupVirtualDisplay=Виртуален екран:
bulgarian.GroupGamepad=Геймпад:
bulgarian.StatusInstallVdd=Настройване на Virtual Display Driver (MttVDD)...
bulgarian.StatusInstallVigem=Настройване на драйвера ViGEmBus...
croatian.TaskAutoStart=Pokreni automatski sa sustavom Windows (Preporučeno)
croatian.TaskFirewall=Dopusti portove Desk2XR (TCP 49152 / UDP 49153) u vatrozidu Windows
croatian.TaskInstallVdd=Instaliraj i Virtual Display Driver (MttVDD) za virtualne zaslone i AR način
croatian.TaskInstallVigem=Instaliraj i upravljački program ViGEmBus (v1.22.0) za Bluetooth kontroler
croatian.GroupNetwork=Mreža:
croatian.GroupVirtualDisplay=Virtualni zaslon:
croatian.GroupGamepad=Gamepad:
croatian.StatusInstallVdd=Postavljanje Virtual Display Driver (MttVDD)...
croatian.StatusInstallVigem=Postavljanje upravljačkog programa ViGEmBus...
slovenian.TaskAutoStart=Zaženi samodejno z Windows (Priporočeno)
slovenian.TaskFirewall=Dovoli vrata Desk2XR (TCP 49152 / UDP 49153) v požarnem zidu Windows
slovenian.TaskInstallVdd=Namesti tudi Virtual Display Driver (MttVDD) za navidezne zaslone in način AR
slovenian.TaskInstallVigem=Namesti tudi gonilnik ViGEmBus (v1.22.0) za igralni plošček Bluetooth
slovenian.GroupNetwork=Omrežje:
slovenian.GroupVirtualDisplay=Navidezni zaslon:
slovenian.GroupGamepad=Igralni plošček:
slovenian.StatusInstallVdd=Nastavljanje Virtual Display Driver (MttVDD)...
slovenian.StatusInstallVigem=Nastavljanje gonilnika ViGEmBus...
greek.TaskAutoStart=Αυτόματη εκκίνηση με τα Windows (Συνιστάται)
greek.TaskFirewall=Να επιτρέπονται οι θύρες Desk2XR (TCP 49152 / UDP 49153) στο Τείχος προστασίας Windows
greek.TaskInstallVdd=Εγκατάσταση και του Virtual Display Driver (MttVDD) για εικονικές οθόνες & λειτουργία AR
greek.TaskInstallVigem=Εγκατάσταση και του οδηγού ViGEmBus (v1.22.0) για χειριστήριο Bluetooth
greek.GroupNetwork=Δίκτυο:
greek.GroupVirtualDisplay=Εικονική οθόνη:
greek.GroupGamepad=Χειριστήριο:
greek.StatusInstallVdd=Ρύθμιση Virtual Display Driver (MttVDD)...
greek.StatusInstallVigem=Ρύθμιση οδηγού ViGEmBus...
swedish.TaskAutoStart=Starta automatiskt med Windows (Rekommenderas)
swedish.TaskFirewall=Tillåt Desk2XR-portar (TCP 49152 / UDP 49153) i Windows-brandväggen
swedish.TaskInstallVdd=Installera även Virtual Display Driver (MttVDD) för virtuella skärmar och AR-läge
swedish.TaskInstallVigem=Installera även ViGEmBus-drivrutin (v1.22.0) för Bluetooth-handkontroll
swedish.GroupNetwork=Nätverk:
swedish.GroupVirtualDisplay=Virtuell skärm:
swedish.GroupGamepad=Handkontroll:
swedish.StatusInstallVdd=Konfigurerar Virtual Display Driver (MttVDD)...
swedish.StatusInstallVigem=Konfigurerar ViGEmBus-drivrutin...
danish.TaskAutoStart=Start automatisk med Windows (Anbefalet)
danish.TaskFirewall=Tillad Desk2XR-porte (TCP 49152 / UDP 49153) i Windows Firewall
danish.TaskInstallVdd=Installer også Virtual Display Driver (MttVDD) til virtuelle skærme og AR-tilstand
danish.TaskInstallVigem=Installer også ViGEmBus-driver (v1.22.0) til Bluetooth-controller
danish.GroupNetwork=Netværk:
danish.GroupVirtualDisplay=Virtuel skærm:
danish.GroupGamepad=Gamepad:
danish.StatusInstallVdd=Opsætter Virtual Display Driver (MttVDD)...
danish.StatusInstallVigem=Opsætter ViGEmBus-driver...
finnish.TaskAutoStart=Käynnistä automaattisesti Windowsin kanssa (Suositus)
finnish.TaskFirewall=Salli Desk2XR-portit (TCP 49152 / UDP 49153) Windowsin palomuurissa
finnish.TaskInstallVdd=Asenna myös Virtual Display Driver (MttVDD) virtuaalinäytöille ja AR-tilalle
finnish.TaskInstallVigem=Asenna myös ViGEmBus-ajuri (v1.22.0) Bluetooth-ohjaimelle
finnish.GroupNetwork=Verkko:
finnish.GroupVirtualDisplay=Virtuaalinäyttö:
finnish.GroupGamepad=Peliohjain:
finnish.StatusInstallVdd=Määritetään Virtual Display Driver (MttVDD)...
finnish.StatusInstallVigem=Määritetään ViGEmBus-ajuria...
norwegian.TaskAutoStart=Start automatisk med Windows (Anbefalt)
norwegian.TaskFirewall=Tillat Desk2XR-porter (TCP 49152 / UDP 49153) i Windows-brannmuren
norwegian.TaskInstallVdd=Installer også Virtual Display Driver (MttVDD) for virtuelle skjermer og AR-modus
norwegian.TaskInstallVigem=Installer også ViGEmBus-driver (v1.22.0) for Bluetooth-kontroller
norwegian.GroupNetwork=Nettverk:
norwegian.GroupVirtualDisplay=Virtuell skjerm:
norwegian.GroupGamepad=Gamepad:
norwegian.StatusInstallVdd=Setter opp Virtual Display Driver (MttVDD)...
norwegian.StatusInstallVigem=Setter opp ViGEmBus-driver...
estonian.TaskAutoStart=Käivita koos Windowsiga automaatselt (Soovitatav)
estonian.TaskFirewall=Luba Desk2XR pordid (TCP 49152 / UDP 49153) Windowsi tulemüüris
estonian.TaskInstallVdd=Paigalda ka Virtual Display Driver (MttVDD) virtuaalekraanide ja AR-režiimi jaoks
estonian.TaskInstallVigem=Paigalda ka ViGEmBus draiver (v1.22.0) Bluetooth-mängupuldi jaoks
estonian.GroupNetwork=Võrk:
estonian.GroupVirtualDisplay=Virtuaalekraan:
estonian.GroupGamepad=Mängupult:
estonian.StatusInstallVdd=Virtual Display Driver (MttVDD) seadistamine...
estonian.StatusInstallVigem=ViGEmBus draiveri seadistamine...
lithuanian.TaskAutoStart=Paleisti automatiškai su Windows (Rekomenduojama)
lithuanian.TaskFirewall=Leisti Desk2XR prievadus (TCP 49152 / UDP 49153) Windows užkardoje
lithuanian.TaskInstallVdd=Taip pat įdiegti Virtual Display Driver (MttVDD) virtualiems ekranams ir AR režimui
lithuanian.TaskInstallVigem=Taip pat įdiegti ViGEmBus tvarkyklę (v1.22.0) Bluetooth valdikliui
lithuanian.GroupNetwork=Tinklas:
lithuanian.GroupVirtualDisplay=Virtualus ekranas:
lithuanian.GroupGamepad=Žaidimų pultas:
lithuanian.StatusInstallVdd=Nustatoma Virtual Display Driver (MttVDD)...
lithuanian.StatusInstallVigem=Nustatoma ViGEmBus tvarkyklė...
latvian.TaskAutoStart=Palaist automātiski ar Windows (Ieteicams)
latvian.TaskFirewall=Atļaut Desk2XR portus (TCP 49152 / UDP 49153) Windows ugunsmūrī
latvian.TaskInstallVdd=Instalēt arī Virtual Display Driver (MttVDD) virtuālajiem ekrāniem un AR režīmam
latvian.TaskInstallVigem=Instalēt arī ViGEmBus draiveri (v1.22.0) Bluetooth kontrolierim
latvian.GroupNetwork=Tīkls:
latvian.GroupVirtualDisplay=Virtuālais ekrāns:
latvian.GroupGamepad=Kontrolieris:
latvian.StatusInstallVdd=Iestata Virtual Display Driver (MttVDD)...
latvian.StatusInstallVigem=Iestata ViGEmBus draiveri...
turkish.TaskAutoStart=Windows başladığında otomatik başlat (Önerilen)
turkish.TaskFirewall=Windows Güvenlik Duvarında Desk2XR bağlantı noktalarına (TCP 49152 / UDP 49153) izin ver
turkish.TaskInstallVdd=Sanal ekranlar ve yalnızca AR modu için Virtual Display Driver (MttVDD) kur
turkish.TaskInstallVigem=Bluetooth oyun kumandası için ViGEmBus sürücüsünü (v1.22.0) kur
turkish.GroupNetwork=Ağ:
turkish.GroupVirtualDisplay=Sanal Ekran:
turkish.GroupGamepad=Oyun Kumandası:
turkish.StatusInstallVdd=Virtual Display Driver (MttVDD) ayarlanıyor...
turkish.StatusInstallVigem=ViGEmBus sürücüsü ayarlanıyor...
arabic.TaskAutoStart=التشغيل تلقائياً عند بدء Windows (موصى به)
arabic.TaskFirewall=السماح بمنافذ Desk2XR (TCP 49152 / UDP 49153) في جدار حماية Windows
arabic.TaskInstallVdd=تثبيت برنامج تشغيل الشاشة الافتراضية (MttVDD) للشاشات الافتراضية ووضع AR
arabic.TaskInstallVigem=تثبيت برنامج تشغيل ViGEmBus (v1.22.0) لدعم يد التحكم عبر Bluetooth
arabic.GroupNetwork=الشبكة:
arabic.GroupVirtualDisplay=الشاشة الافتراضية:
arabic.GroupGamepad=يد التحكم:
arabic.StatusInstallVdd=جارٍ إعداد برنامج تشغيل الشاشة الافتراضية (MttVDD)...
arabic.StatusInstallVigem=جارٍ إعداد برنامج تشغيل ViGEmBus...
hindi.TaskAutoStart=Windows शुरू होने पर स्वतः प्रारंभ करें (अनुशंसित)
hindi.TaskFirewall=Windows फ़ायरवॉल में Desk2XR पोर्ट (TCP 49152 / UDP 49153) की अनुमति दें
hindi.TaskInstallVdd=वर्चुअल स्क्रीन और AR-Only मोड के लिए Virtual Display Driver (MttVDD) भी इंस्टॉल करें
hindi.TaskInstallVigem=Bluetooth गेमपैड के लिए ViGEmBus ड्राइवर (v1.22.0) भी इंस्टॉल करें
hindi.GroupNetwork=नेटवर्क:
hindi.GroupVirtualDisplay=वर्चुअल डिस्प्ले:
hindi.GroupGamepad=गेमपैड:
hindi.StatusInstallVdd=Virtual Display Driver (MttVDD) सेट किया जा रहा है...
hindi.StatusInstallVigem=ViGEmBus ड्राइवर सेट किया जा रहा है...
thai.TaskAutoStart=เริ่มอัตโนมัติเมื่อเปิด Windows (แนะนำ)
thai.TaskFirewall=อนุญาตพอร์ต Desk2XR (TCP 49152 / UDP 49153) ในไฟร์วอลล์ Windows
thai.TaskInstallVdd=ติดตั้ง Virtual Display Driver (MttVDD) สำหรับจอเสมือนและโหมด AR ด้วย
thai.TaskInstallVigem=ติดตั้งไดรเวอร์ ViGEmBus (v1.22.0) สำหรับเกมแพด Bluetooth ด้วย
thai.GroupNetwork=เครือข่าย:
thai.GroupVirtualDisplay=จอเสมือน:
thai.GroupGamepad=เกมแพด:
thai.StatusInstallVdd=กำลังตั้งค่า Virtual Display Driver (MttVDD)...
thai.StatusInstallVigem=กำลังตั้งค่าไดรเวอร์ ViGEmBus...
vietnamese.TaskAutoStart=Tự động khởi chạy cùng Windows (Khuyên dùng)
vietnamese.TaskFirewall=Cho phép cổng Desk2XR (TCP 49152 / UDP 49153) trong Tường lửa Windows
vietnamese.TaskInstallVdd=Cài thêm Virtual Display Driver (MttVDD) cho màn hình ảo và chế độ chỉ AR
vietnamese.TaskInstallVigem=Cài thêm trình điều khiển ViGEmBus (v1.22.0) cho tay cầm Bluetooth
vietnamese.GroupNetwork=Mạng:
vietnamese.GroupVirtualDisplay=Màn hình ảo:
vietnamese.GroupGamepad=Tay cầm:
vietnamese.StatusInstallVdd=Đang thiết lập Virtual Display Driver (MttVDD)...
vietnamese.StatusInstallVigem=Đang thiết lập trình điều khiển ViGEmBus...
indonesian.TaskAutoStart=Jalankan otomatis saat Windows dimulai (Disarankan)
indonesian.TaskFirewall=Izinkan port Desk2XR (TCP 49152 / UDP 49153) di Windows Firewall
indonesian.TaskInstallVdd=Instal juga Virtual Display Driver (MttVDD) untuk layar virtual & mode AR
indonesian.TaskInstallVigem=Instal juga driver ViGEmBus (v1.22.0) untuk gamepad Bluetooth
indonesian.GroupNetwork=Jaringan:
indonesian.GroupVirtualDisplay=Layar Virtual:
indonesian.GroupGamepad=Gamepad:
indonesian.StatusInstallVdd=Menyiapkan Virtual Display Driver (MttVDD)...
indonesian.StatusInstallVigem=Menyiapkan driver ViGEmBus...

[Tasks]
Name: "autostart"; Description: "{cm:TaskAutoStart}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "firewall"; Description: "{cm:TaskFirewall}"; GroupDescription: "{cm:GroupNetwork}"; Check: IsAdminInstallMode
Name: "installvdd"; Description: "{cm:TaskInstallVdd}"; GroupDescription: "{cm:GroupVirtualDisplay}"; Flags: unchecked
Name: "installvigem"; Description: "{cm:TaskInstallVigem}"; GroupDescription: "{cm:GroupGamepad}"; Flags: unchecked

[InstallDelete]
Type: filesandordirs; Name: "{userpf}\Desk2XR Host"

[Files]
#if FileExists("..\build\desk2xr-host-arm64.exe")
Source: "..\build\desk2xr-host-arm64.exe"; DestDir: "{app}"; DestName: "desk2xr-host.exe"; Flags: ignoreversion; Check: IsArm64
Source: "..\build\desk2xr-host.exe"; DestDir: "{app}"; DestName: "desk2xr-host.exe"; Flags: ignoreversion; Check: not IsArm64
#else
Source: "..\build\desk2xr-host.exe"; DestDir: "{app}"; Flags: ignoreversion
#endif
#if FileExists("..\build\desk2xr-vcam-arm64.dll")
Source: "..\build\desk2xr-vcam-arm64.dll"; DestDir: "{app}"; DestName: "desk2xr-vcam.dll"; Flags: ignoreversion restartreplace; Check: IsArm64 and ShouldInstallVcamDll
Source: "..\build\desk2xr-vcam.dll"; DestDir: "{app}"; DestName: "desk2xr-vcam.dll"; Flags: ignoreversion restartreplace; Check: (not IsArm64) and ShouldInstallVcamDll
#else
Source: "..\build\desk2xr-vcam.dll"; DestDir: "{app}"; Flags: ignoreversion restartreplace; Check: ShouldInstallVcamDll
#endif
Source: "..\build\adb\adb.exe"; DestDir: "{app}\adb"; Flags: ignoreversion; Check: ShouldInstallBundledAdb
Source: "..\build\adb\AdbWinApi.dll"; DestDir: "{app}\adb"; Flags: ignoreversion; Check: ShouldInstallBundledAdb
Source: "..\build\adb\AdbWinUsbApi.dll"; DestDir: "{app}\adb"; Flags: ignoreversion; Check: ShouldInstallBundledAdb
#if FileExists("..\build\adb\NOTICE.txt")
Source: "..\build\adb\NOTICE.txt"; DestDir: "{app}\adb"; Flags: ignoreversion; Check: ShouldInstallBundledAdb
#endif
#if FileExists("..\build\tsbridge\desk2xr-tsbridge-arm64.exe")
Source: "..\build\tsbridge\desk2xr-tsbridge-arm64.exe"; DestDir: "{app}\tsbridge"; DestName: "desk2xr-tsbridge.exe"; Flags: ignoreversion; Check: IsArm64 and ShouldInstallBundledTsBridge
Source: "..\build\tsbridge\desk2xr-tsbridge.exe"; DestDir: "{app}\tsbridge"; DestName: "desk2xr-tsbridge.exe"; Flags: ignoreversion; Check: (not IsArm64) and ShouldInstallBundledTsBridge
#elif FileExists("..\build\tsbridge\desk2xr-tsbridge.exe")
Source: "..\build\tsbridge\desk2xr-tsbridge.exe"; DestDir: "{app}\tsbridge"; Flags: ignoreversion; Check: ShouldInstallBundledTsBridge
#endif
#if FileExists("..\build\tsbridge\NOTICE.txt")
Source: "..\build\tsbridge\NOTICE.txt"; DestDir: "{app}\tsbridge"; Flags: ignoreversion; Check: ShouldInstallBundledTsBridge
#endif
#if FileExists("..\build\vrdriver\desk2xr\bin\win64\driver_desk2xr.dll")
Source: "..\build\vrdriver\desk2xr\bin\win64\driver_desk2xr.dll"; DestDir: "{app}\vrdriver\desk2xr\bin\win64"; Flags: ignoreversion restartreplace; Check: (not IsArm64) and ShouldInstallVrDriverDll
Source: "..\build\vrdriver\desk2xr\driver.vrdrivermanifest"; DestDir: "{app}\vrdriver\desk2xr"; Flags: ignoreversion; Check: not IsArm64
Source: "..\build\vrdriver\desk2xr\resources\settings\default.vrsettings"; DestDir: "{app}\vrdriver\desk2xr\resources\settings"; Flags: ignoreversion; Check: not IsArm64
Source: "..\build\vrdriver\desk2xr\resources\rendermodels\desk2xr_hand\desk2xr_hand.obj"; DestDir: "{app}\vrdriver\desk2xr\resources\rendermodels\desk2xr_hand"; Flags: ignoreversion; Check: not IsArm64
Source: "..\build\vrdriver\desk2xr\resources\rendermodels\desk2xr_hand\desk2xr_hand.json"; DestDir: "{app}\vrdriver\desk2xr\resources\rendermodels\desk2xr_hand"; Flags: ignoreversion; Check: not IsArm64
#endif
Source: "..\..\scripts\Update-VirtualDisplayDriver.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\scripts\Install-ViGEmBusDriver.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\..\README.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Desk2XR Host"; Filename: "{app}\desk2xr-host.exe"; Parameters: "--show-ui"; IconFilename: "{app}\desk2xr-host.exe"; AppUserModelID: "TorchKatsuragi.Desk2XR.Host"
Name: "{autodesktop}\Desk2XR Host"; Filename: "{app}\desk2xr-host.exe"; Parameters: "--show-ui"; IconFilename: "{app}\desk2xr-host.exe"; AppUserModelID: "TorchKatsuragi.Desk2XR.Host"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Desk2XRHost"; ValueData: """{app}\desk2xr-host.exe"" --minimized"; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host TCP"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host UDP"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host App"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host ADB"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host TSBridge"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall add rule name=""Desk2XR Host TCP"" dir=in action=allow protocol=TCP localport=49152"; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall add rule name=""Desk2XR Host UDP"" dir=in action=allow protocol=UDP localport=49153"; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall add rule name=""Desk2XR Host App"" dir=in action=allow program=""{app}\desk2xr-host.exe"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall add rule name=""Desk2XR Host ADB"" dir=in action=allow program=""{app}\adb\adb.exe"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall add rule name=""Desk2XR Host TSBridge"" dir=in action=allow program=""{app}\tsbridge\desk2xr-tsbridge.exe"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\Update-VirtualDisplayDriver.ps1"""; Tasks: installvdd; StatusMsg: "{cm:StatusInstallVdd}"
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\Install-ViGEmBusDriver.ps1"""; Tasks: installvigem; StatusMsg: "{cm:StatusInstallVigem}"
Filename: "{app}\desk2xr-host.exe"; Parameters: "--install-service"; Flags: runhidden waituntilterminated; Check: IsAdminInstallMode
Filename: "{app}\desk2xr-host.exe"; Parameters: "--show-ui"; Description: "{cm:LaunchProgram,Desk2XR Host}"; Flags: nowait postinstall skipifsilent runasoriginaluser
Filename: "{app}\desk2xr-host.exe"; Parameters: "--launch-user-host --minimized"; Flags: runhidden waituntilterminated; Check: WizardSilent and IsAdminInstallMode
Filename: "{app}\desk2xr-host.exe"; Parameters: "--minimized"; Flags: nowait runasoriginaluser; Check: WizardSilent and (not IsAdminInstallMode)

[UninstallRun]
Filename: "{app}\adb\adb.exe"; Parameters: "kill-server"; Flags: runhidden waituntilterminated; RunOnceId: "KillDesk2XRAdb"
Filename: "taskkill.exe"; Parameters: "/IM desk2xr-tsbridge.exe /F"; Flags: runhidden; RunOnceId: "KillDesk2XRTsBridge"
Filename: "{app}\desk2xr-host.exe"; Parameters: "--uninstall-service"; Flags: runhidden waituntilterminated; Check: IsAdminInstallMode; RunOnceId: "UninstallSysService"
Filename: "taskkill.exe"; Parameters: "/IM desk2xr-host.exe /F"; Flags: runhidden; RunOnceId: "KillDesk2XRHost"
Filename: "taskkill.exe"; Parameters: "/IM Desk2XRHost.exe /F"; Flags: runhidden; RunOnceId: "KillDesk2XRHostLegacy"
Filename: "{app}\desk2xr-host.exe"; Parameters: "--unregister-vr-driver"; Flags: runhidden waituntilterminated; RunOnceId: "UnregisterVrDriver"
Filename: "{app}\desk2xr-host.exe"; Parameters: "--restore-displays"; Flags: runhidden; RunOnceId: "RestoreDisplays"
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host TCP"""; Flags: runhidden; Check: IsAdminInstallMode; RunOnceId: "DelFwTcp"
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host UDP"""; Flags: runhidden; Check: IsAdminInstallMode; RunOnceId: "DelFwUdp"
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host App"""; Flags: runhidden; Check: IsAdminInstallMode; RunOnceId: "DelFwApp"
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host ADB"""; Flags: runhidden; Check: IsAdminInstallMode; RunOnceId: "DelFwAdb"

[Code]
var
  gUpdateBundledAdb: Boolean;
  gUpdateBundledTsBridge: Boolean;
  gUpdateVcamDll: Boolean;
  gUpdateVrDriverDll: Boolean;
  gInstallCompleted: Boolean;

function InitializeSetup(): Boolean;
begin
  gUpdateBundledAdb := True;
  gUpdateBundledTsBridge := True;
  gUpdateVcamDll := True;
  gUpdateVrDriverDll := True;
  gInstallCompleted := False;
  Result := True;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssDone then
    gInstallCompleted := True;
end;

function IsSelfUpdateTopologyPreserveActive(): Boolean;
begin
  Result := (ExpandConstant('{param:DESK2XR_SELF_UPDATE|0}') = '1');
end;

function ShouldInstallBundledAdb(): Boolean;
begin
  Result := gUpdateBundledAdb;
end;

function ShouldInstallBundledTsBridge(): Boolean;
begin
  Result := gUpdateBundledTsBridge;
end;

function ShouldInstallVcamDll(): Boolean;
begin
  Result := gUpdateVcamDll;
end;

function ShouldInstallVrDriverDll(): Boolean;
begin
  Result := gUpdateVrDriverDll;
end;

procedure CleanupStaleOldBackups(const DirPath, Pattern: String);
var
  FindRec: TFindRec;
begin
  if FindFirst(AddBackslash(DirPath) + Pattern, FindRec) then
  begin
    try
      repeat
        if (FindRec.Attributes and FILE_ATTRIBUTE_DIRECTORY) = 0 then
          DeleteFile(AddBackslash(DirPath) + FindRec.Name);
      until not FindNext(FindRec);
    finally
      FindClose(FindRec);
    end;
  end;
end;

procedure TryRenameAsideLockedFile(const FilePath: String);
var
  BackupPath: String;
begin
  if FileExists(FilePath) then
  begin
    BackupPath := FilePath + '.old.' + GetDateTimeString('yyyymmddhhnnss', #0, #0);
    RenameFile(FilePath, BackupPath);
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  ResultCode: Integer;
  InstAdbPath: String;
  InstTsPath: String;
  InstVcamPath: String;
  InstVrDriverDir: String;
  InstVrDriverPath: String;
begin
  gUpdateBundledAdb := True;
  gUpdateBundledTsBridge := True;
  gUpdateVcamDll := True;
  gUpdateVrDriverDll := True;
  InstAdbPath := ExpandConstant('{app}\adb\adb.exe');
  if FileExists(InstAdbPath) and
     FileExists(ExpandConstant('{app}\adb\AdbWinApi.dll')) and
     FileExists(ExpandConstant('{app}\adb\AdbWinUsbApi.dll')) then
  begin
    try
      ExtractTemporaryFile('adb.exe');
      if SameText(GetSHA256OfFile(InstAdbPath), GetSHA256OfFile(ExpandConstant('{tmp}\adb.exe'))) then
        gUpdateBundledAdb := False;
    except
      gUpdateBundledAdb := True;
    end;
  end;

  InstTsPath := ExpandConstant('{app}\tsbridge\desk2xr-tsbridge.exe');
  if FileExists(InstTsPath) then
  begin
    try
      ExtractTemporaryFile('desk2xr-tsbridge.exe');
      if SameText(GetSHA256OfFile(InstTsPath), GetSHA256OfFile(ExpandConstant('{tmp}\desk2xr-tsbridge.exe'))) then
        gUpdateBundledTsBridge := False;
    except
      gUpdateBundledTsBridge := True;
    end;
  end;

  CleanupStaleOldBackups(ExpandConstant('{app}'), 'desk2xr-vcam.dll.old.*');
  InstVrDriverDir := ExpandConstant('{app}\vrdriver\desk2xr\bin\win64');
  CleanupStaleOldBackups(InstVrDriverDir, 'driver_desk2xr.dll.old.*');

  InstVcamPath := ExpandConstant('{app}\desk2xr-vcam.dll');
  if FileExists(InstVcamPath) then
  begin
    try
      ExtractTemporaryFile('desk2xr-vcam.dll');
      if SameText(GetSHA256OfFile(InstVcamPath), GetSHA256OfFile(ExpandConstant('{tmp}\desk2xr-vcam.dll'))) then
        gUpdateVcamDll := False;
    except
      gUpdateVcamDll := True;
    end;
  end;

#if FileExists("..\build\vrdriver\desk2xr\bin\win64\driver_desk2xr.dll")
  if not IsArm64 then
  begin
    InstVrDriverPath := AddBackslash(InstVrDriverDir) + 'driver_desk2xr.dll';
    if FileExists(InstVrDriverPath) then
    begin
      try
        ExtractTemporaryFile('driver_desk2xr.dll');
        if SameText(GetSHA256OfFile(InstVrDriverPath), GetSHA256OfFile(ExpandConstant('{tmp}\driver_desk2xr.dll'))) then
          gUpdateVrDriverDll := False;
      except
        gUpdateVrDriverDll := True;
      end;
    end;
  end;
#endif

  if gUpdateBundledAdb and FileExists(InstAdbPath) then
    Exec(InstAdbPath, 'kill-server', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec('taskkill.exe', '/IM desk2xr-tsbridge.exe /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  if FileExists(ExpandConstant('{app}\desk2xr-host.exe')) then
    Exec(ExpandConstant('{app}\desk2xr-host.exe'), '--stop-service', '', SW_HIDE, ewWaitUntilTerminated, ResultCode)
  else
    Exec('sc.exe', 'stop Desk2XRHostService', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec('taskkill.exe', '/IM desk2xr-host.exe /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec('taskkill.exe', '/IM Desk2XRHost.exe /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec('net.exe', 'stop FrameServer /y', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  if gUpdateVcamDll then
    TryRenameAsideLockedFile(InstVcamPath);
#if FileExists("..\build\vrdriver\desk2xr\bin\win64\driver_desk2xr.dll")
  if (not IsArm64) and gUpdateVrDriverDll then
    TryRenameAsideLockedFile(InstVrDriverPath);
#endif
  if (not IsSelfUpdateTopologyPreserveActive()) and FileExists(ExpandConstant('{app}\desk2xr-host.exe')) then
  begin
    if not ExecAsOriginalUser(ExpandConstant('{app}\desk2xr-host.exe'), '--restore-displays', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
      Exec(ExpandConstant('{app}\desk2xr-host.exe'), '--restore-displays', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  end;
  Result := '';
end;

procedure DeinitializeSetup();
var
  ResultCode: Integer;
  InstExe: String;
begin
  if not gInstallCompleted then
  begin
    InstExe := ExpandConstant('{app}\desk2xr-host.exe');
    if FileExists(InstExe) then
    begin
      RegDeleteValue(HKEY_CURRENT_USER, 'Software\Desk2XR', 'SelfUpdatePreserveUntilUnix');
      DeleteFile(ExpandConstant('{localappdata}\Desk2XRHost\self_update_preserve_topology.flag'));
      if not ExecAsOriginalUser(InstExe, '--restore-displays', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
        Exec(InstExe, '--restore-displays', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
      if IsAdminInstallMode then
      begin
        Exec('sc.exe', 'start Desk2XRHostService', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
        Exec(InstExe, '--launch-user-host --minimized', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
      end
      else
        ExecAsOriginalUser(InstExe, '--minimized', '', SW_HIDE, ewNoWait, ResultCode);
    end;
  end;
end;