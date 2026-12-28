import Foundation

extension AppLanguage {
    // Newline-delimited UTF-8 localization tables (one key list and one value block per language).
    static let strings: [String: [String: String]] = {
        let keys = rawKeys.split(separator: "\n", omittingEmptySubsequences: false).map(String.init)
        var result: [String: [String: String]] = [:]
        result.reserveCapacity(rawTables.count)
        for (code, block) in rawTables {
            let values = block.split(separator: "\n", omittingEmptySubsequences: false)
            var table: [String: String] = [:]
            table.reserveCapacity(keys.count + (code == "en" ? englishOnlyStrings.count : 0))
            for (key, value) in zip(keys, values) {
                table[key] = String(value)
            }
            if code == "en" {
                for (key, value) in englishOnlyStrings {
                    table[key] = value
                }
            }
            result[code] = table
        }
        return result
    }()

    // English-only technical/backend errors (AppLanguage.t falls back to "en" automatically).
    private static let englishOnlyStrings: [String: String] = [
        "direct.noInterface": "No active network connection",
        "devices.errorTitle": "Could not load devices",
        "alert.openFailed": "Could not open {name}",
        "alert.checkTailscale": "Check that both devices are connected to Tailscale.",
        "alert.launchAtLoginFailed": "Could not update Launch at Login",
        "alert.remoteUnlockFailed": "Could not update Remote Unlock",
        "alert.launchAtLoginSummary": "macOS could not update the login item for TailRemote.",
        "alert.remoteUnlockSummary": "macOS could not update the Remote Unlock background service.",
        "alert.loginItemRequiresApproval": "Enable TailRemote under Allow in the Background (or Background App Activity) in System Settings → General → Login Items & Extensions, then try again.",
        "ai.directFailed": "Direct network couldn’t start on this port.",
        "ai.tailscaleFailed": "Tailscale connection hit an unexpected issue.",
        "tailscale.tunRequired": "Tailscale requires TUN mode (userspace unsupported).",
    ]

    private static let rawKeys = """
    menu.local
    menu.connected
    menu.looking
    menu.noPeers
    menu.controlling
    menu.unavailable
    menu.open
    menu.connectTailscale
    menu.quit
    menu.trayQuit
    status.connected
    status.ready
    status.setupNeeded
    status.offline
    perm.title
    perm.screenName
    perm.screenDesc
    perm.accessibilityName
    perm.accessibilityDesc
    perm.grant
    perm.granted
    share.title
    share.scanOrCopy
    share.connecting
    share.copied
    share.copyLink
    tailscale.httpsRequired
    tailscale.openConsole
    tailscale.getTailscale
    tailscale.notInstalled
    direct.title
    direct.active
    direct.inactive
    direct.rotateHelp
    direct.portTooltip
    direct.portTitle
    direct.portApply
    direct.portHint
    direct.portInvalid
    devices.title
    devices.looking
    devices.emptyTitle
    devices.emptySub
    devices.controlling
    devices.online
    devices.offline
    devices.connect
    devices.connected
    devices.show
    footer.remoteUnlock
    footer.remoteUnlockHelp
    footer.launchAtLogin
    alert.ok
    ai.copy
    ai.copied
    devices.wake
    devices.waking
    devices.wakeNoRelay
    devices.wakeFailed
    time.justNow
    time.minAgo
    time.hourAgo
    time.dayAgo
    direct.tokenTitle
    direct.tokenNone
    direct.tokenTooltip
    direct.tokenSetTitle
    direct.tokenPlaceholder
    direct.tokenHint
    direct.tokenInvalid
    direct.pin
    direct.pinned
    direct.pinHelpOff
    direct.pinHelpOn
    direct.rotateHelpPinned
    footer.versionHelp
    direct.codeTitle
    direct.codeHelp
    direct.codeCopyHelp
    direct.copyCode
    direct.copyAddress
    direct.totpTitle
    direct.totpHelp
    direct.scanHelp
    """

    private static let rawTables: [(String, String)] = [
        ("en", """
        TailRemote · Local
        TailRemote · {count} connected
        Looking for desktops…
        No other desktops online
        {name} · Controlling this Mac
        {name} · Unavailable
        Show Window
        Connect to Tailscale
        Quit TailRemote
        Quit
        {count} connected
        Ready
        Setup needed
        Offline
        macOS permissions needed
        Screen Recording
        View this Mac’s screen
        Accessibility
        Control mouse and keyboard
        Grant
        Granted
        Share This Mac
        Scan with your phone, or copy the link
        Connecting to Tailscale…
        Copied
        Copy Link
        Enable HTTPS Certificates in Tailscale Admin
        Open Console
        Get Tailscale
        Tailscale isn’t installed.
        Direct Network
        All interfaces active · choose an address to share
        Also allow Wi-Fi, EasyTier, NetBird, or WireGuard
        Reset access token and sign out existing browsers
        Click to change port
        Direct Network Port
        Apply
        1024-65535 (excluding 7443 and 17581)
        Enter a port between 1024 and 65535 (not 7443 or 17581).
        My Devices
        Looking for your other devices…
        No other devices yet
        Open TailRemote on another computer to connect in one click, or scan the QR code above from your phone.
        Controlling this Mac
        Online
        Offline
        Connect
        Connected
        Show
        Remote unlock
        Allow typing your password remotely on the macOS Lock Screen
        Launch at login
        OK
        Copy for AI
        Copied · Paste to AI
        Wake
        Waking up…
        No LAN relay
        Wake failed
        just now
        {n}m ago
        {n}h ago
        {n}d ago
        Token
        none
        Click to set your own access token
        Access Token
        MYROOM24
        6-32 letters or digits · a token you set becomes fixed
        Use 6-32 letters or digits. A 6-character token cannot contain O, I, or L.
        Fix token
        Fixed
        Keep this access token when Direct Network is turned off and on again
        Token fixed · reused when you turn Direct Network back on · click to release
        Release the fixed token to generate a new one
        Version {version} · this build never updates itself
        Passcode
        The 6-digit code changes every {period}s.
        Click to copy the code.
        Copy Code
        Copy Address
        Two-step code
        Viewers sign in with a 6-digit code generated from the QR code.
        Scan with an authenticator app
        """),
        ("zh-Hans", """
        TailRemote · 仅本地
        TailRemote · {count} 个连接
        正在查找设备…
        暂无其他在线设备
        {name} · 正在控制此 Mac
        {name} · 不可用
        显示窗口
        连接 Tailscale
        退出 TailRemote
        退出
        {count} 个连接
        就绪
        待授权
        离线
        需要 macOS 权限
        屏幕录制
        查看此 Mac 的屏幕画面
        辅助功能
        远程控制鼠标与键盘
        去授权
        已授权
        共享此 Mac
        用手机扫码，或复制链接
        正在连接 Tailscale…
        已复制
        复制链接
        请在 Tailscale 控制台开启 HTTPS 证书
        打开控制台
        获取 Tailscale
        尚未安装 Tailscale。
        直连网络
        所有网络已就绪 · 选择要共享的地址
        同时支持 Wi-Fi、EasyTier、NetBird 或 WireGuard
        重置访问口令并断开已连接的浏览器
        点击修改端口
        直连网络端口
        应用
        1024-65535（不含 7443 与 17581）
        请输入 1024 至 65535 之间的端口（不能为 7443 或 17581）。
        我的设备
        正在查找其他设备…
        暂无其他设备
        在另一台电脑打开 TailRemote 即可一键连接，或用手机扫描上方二维码。
        正在控制此 Mac
        在线
        离线
        连接
        已连接
        切换
        远程解锁
        允许在 macOS 锁屏界面远程输入密码
        开机自启
        好
        复制给 AI 排错
        已复制 · 粘贴给 AI
        唤醒
        正在唤醒…
        无局域网中继
        唤醒失败
        刚刚
        {n} 分钟前
        {n} 小时前
        {n} 天前
        口令
        未设置
        点击自定义访问口令
        访问口令
        MYROOM24
        6-32 位字母或数字 · 手动设置口令后会自动固定
        请输入 6-32 位字母或数字；6 位口令不能包含 O、I、L。
        固定口令
        已固定
        固定后，关闭再打开直连网络仍使用当前口令
        口令已固定，关闭再打开都会沿用 · 点击解除固定
        解除固定后才能生成新口令
        版本 {version} · 此版本不会自动更新
        验证码
        6 位验证码每 {period} 秒刷新一次。
        点击复制验证码。
        复制验证码
        复制地址
        两步验证
        访客使用扫码生成的 6 位验证码登录。
        使用验证器 App 扫码
        """),
        ("zh-Hant", """
        TailRemote · 僅本機
        TailRemote · {count} 個已連線
        正在搜尋裝置…
        暫無其他線上裝置
        {name} · 正在控制此 Mac
        {name} · 無法使用
        顯示視窗
        連線至 Tailscale
        結束 TailRemote
        結束
        {count} 個已連線
        就緒
        待授權
        離線
        需要 macOS 權限
        螢幕錄製
        檢視此 Mac 的螢幕畫面
        輔助使用
        遠端控制滑鼠與鍵盤
        前往授權
        已授權
        分享此 Mac
        用手機掃描 QR 碼，或複製連結
        正在連線至 Tailscale…
        已複製
        複製連結
        請在 Tailscale 管理主控台開啟 HTTPS 憑證
        開啟主控台
        取得 Tailscale
        尚未安裝 Tailscale。
        直連網路
        所有介面已啟用 · 選擇要分享的位址
        同時支援 Wi-Fi、EasyTier、NetBird 或 WireGuard
        重設存取權杖並登出現有瀏覽器
        點擊變更連接埠
        直連網路連接埠
        套用
        1024-65535（不含 7443 與 17581）
        請輸入 1024 至 65535 之間的連接埠（不可為 7443 或 17581）。
        我的裝置
        正在搜尋其他裝置…
        尚無其他裝置
        在另一台電腦開啟 TailRemote 即可一鍵連線，或用手機掃描上方 QR 碼。
        正在控制此 Mac
        線上
        離線
        連線
        已連線
        切換
        遠端解鎖
        允許在 macOS 鎖定畫面遠端輸入密碼
        登入時啟動
        好
        複製給 AI 診斷
        已複製 · 貼給 AI
        喚醒
        正在喚醒…
        無同區網中繼
        喚醒失敗
        剛剛
        {n} 分鐘前
        {n} 小時前
        {n} 天前
        權杖
        未設定
        點擊自訂存取權杖
        存取權杖
        MYROOM24
        6-32 個字母或數字 · 手動設定權杖後會自動固定
        請輸入 6-32 個字母或數字；6 字權杖不可包含 O、I、L。
        固定權杖
        已固定
        固定後，關閉再開啟直連網路仍使用目前權杖
        權杖已固定，關閉再開啟都會沿用 · 點擊解除固定
        解除固定後才能產生新權杖
        版本 {version} · 此版本不會自動更新
        驗證碼
        6 位驗證碼每 {period} 秒更新一次。
        點擊複製驗證碼。
        複製驗證碼
        複製位址
        兩步驗證
        訪客使用掃描 QR 碼產生的 6 位驗證碼登入。
        使用驗證器 App 掃描
        """),
        ("ja", """
        TailRemote · ローカル
        TailRemote · {count} 件接続中
        デバイスを検索中…
        他にオンラインのデスクトップはありません
        {name} · この Mac を操作中
        {name} · 利用不可
        ウィンドウを表示
        Tailscale に接続
        TailRemote を終了
        終了
        {count} 件接続中
        準備完了
        設定が必要
        オフライン
        macOS の権限が必要です
        画面収録
        この Mac の画面を表示
        アクセシビリティ
        マウスとキーボードを操作
        許可
        許可済み
        この Mac を共有
        スマホでスキャンするか、リンクをコピー
        Tailscale に接続中…
        コピー済み
        リンクをコピー
        Tailscale 管理画面で HTTPS 証明書を有効にしてください
        管理画面を開く
        Tailscale を入手
        Tailscale がインストールされていません。
        ダイレクト接続
        全インターフェース有効 · 共有するアドレスを選択
        Wi-Fi、EasyTier、NetBird、WireGuard にも対応
        アクセストークンをリセットし、接続中のブラウザを切断
        クリックしてポートを変更
        ダイレクト接続ポート
        適用
        1024-65535（7443 と 17581 を除く）
        1024〜65535 のポートを入力してください（7443・17581 は不可）。
        マイデバイス
        他のデバイスを検索中…
        他のデバイスはありません
        別のコンピューターで TailRemote を開いてワンクリックで接続するか、スマホで上の QR コードを読み取ってください。
        この Mac を操作中
        オンライン
        オフライン
        接続
        接続済み
        表示
        リモートロック解除
        macOS のロック画面でリモートからのパスワード入力を許可
        ログイン時に起動
        OK
        AI 診断用にコピー
        コピー済み · AI に貼り付け
        スリープ解除
        起動中…
        LAN 中継なし
        スリープ解除に失敗
        たった今
        {n}分前
        {n}時間前
        {n}日前
        トークン
        未設定
        クリックしてアクセストークンを設定
        アクセストークン
        MYROOM24
        6〜32 文字の英数字 · 手動で設定すると固定されます
        6〜32 文字の英数字を使ってください。6 文字のトークンに O、I、L は使えません。
        トークンを固定
        固定済み
        固定すると接続を切り替えても同じトークンを使い続けます
        トークンは固定中 · 再度オンにしてもそのまま利用できます · クリックで解除
        固定を解除すると新しいトークンを作成できます
        バージョン {version} · このビルドは自動更新されません
        パスコード
        6桁のコードは{period}秒ごとに変わります。
        クリックしてコードをコピー。
        コードをコピー
        アドレスをコピー
        2段階コード
        閲覧側はQRコードから生成された6桁のコードでサインインします。
        認証アプリでQRコードをスキャン
        """),
        ("ko", """
        TailRemote · 로컬
        TailRemote · {count}개 연결됨
        기기 검색 중…
        온라인 상태인 다른 데스크톱 없음
        {name} · 이 Mac 제어 중
        {name} · 사용 불가
        창 표시
        Tailscale 연결
        TailRemote 종료
        종료
        {count}개 연결됨
        준비됨
        설정 필요
        오프라인
        macOS 권한 필요
        화면 기록
        이 Mac 화면 보기
        손쉬운 사용
        마우스 및 키보드 제어
        허용
        허용됨
        이 Mac 공유
        휴대폰으로 스캔하거나 링크 복사
        Tailscale에 연결 중…
        복사됨
        링크 복사
        Tailscale 관리 콘솔에서 HTTPS 인증서를 활성화하세요
        콘솔 열기
        Tailscale 받기
        Tailscale이 설치되어 있지 않습니다.
        직접 연결
        모든 네트워크 활성 · 공유할 주소 선택
        Wi-Fi, EasyTier, NetBird, WireGuard 연결도 허용
        액세스 토큰 재설정 및 기존 브라우저 로그아웃
        클릭하여 포트 변경
        직접 연결 포트
        적용
        1024-65535 (7443, 17581 제외)
        1024~65535 사이의 포트를 입력하세요 (7443, 17581 제외).
        내 기기
        다른 기기 검색 중…
        다른 기기가 아직 없습니다
        다른 컴퓨터에서 TailRemote를 열어 원클릭으로 연결하거나 위 QR 코드를 스캔하세요.
        이 Mac 제어 중
        온라인
        오프라인
        연결
        연결됨
        전환
        원격 잠금 해제
        macOS 잠금 화면에서 원격으로 암호 입력 허용
        로그인 시 실행
        확인
        AI용으로 복사
        복사됨 · AI에 붙여넣기
        깨우기
        깨우는 중…
        동일 LAN 릴레이 없음
        깨우기 실패
        방금 전
        {n}분 전
        {n}시간 전
        {n}일 전
        토큰
        없음
        클릭하여 액세스 토큰을 직접 설정
        액세스 토큰
        MYROOM24
        6-32자 영문 대문자와 숫자 · 토큰을 설정하면 고정됩니다
        6-32자의 영문 대문자와 숫자를 사용하세요. 6자리 토큰에는 O, I, L을 쓸 수 없습니다.
        토큰 고정
        고정됨
        고정하면 연결을 껐다 켜도 같은 토큰을 사용합니다
        토큰 고정 중 · 다시 켜도 그대로 사용됩니다 · 클릭하여 해제
        고정을 해제해야 새 토큰을 만들 수 있습니다
        버전 {version} · 이 빌드는 자동으로 업데이트되지 않습니다
        인증 코드
        6자리 코드는 {period}초마다 변경됩니다.
        클릭하여 코드를 복사합니다.
        코드 복사
        주소 복사
        2단계 코드
        방문자는 QR 코드로 생성된 6자리 코드로 로그인합니다.
        인증 앱으로 QR 코드 스캔
        """),
        ("de", """
        TailRemote · Lokal
        TailRemote · {count} verbunden
        Suche nach Desktops…
        Keine weiteren Desktops online
        {name} · Steuert diesen Mac
        {name} · Nicht verfügbar
        Fenster anzeigen
        Mit Tailscale verbinden
        TailRemote beenden
        Beenden
        {count} verbunden
        Bereit
        Einrichtung nötig
        Offline
        macOS-Berechtigungen erforderlich
        Bildschirmaufnahme
        Bildschirm anzeigen
        Bedienungshilfen
        Maus & Tastatur steuern
        Erlauben
        Erlaubt
        Diesen Mac teilen
        Mit dem Handy scannen oder Link kopieren
        Verbindung zu Tailscale…
        Kopiert
        Link kopieren
        HTTPS-Zertifikate in der Tailscale-Konsole aktivieren
        Konsole öffnen
        Tailscale herunterladen
        Tailscale ist nicht installiert.
        Direktnetzwerk
        Alle Schnittstellen aktiv · Adresse zum Teilen wählen
        Auch WLAN, EasyTier, NetBird oder WireGuard zulassen
        Zugriffstoken zurücksetzen und aktive Browser abmelden
        Zum Ändern des Ports klicken
        Direktnetzwerk-Port
        Übernehmen
        1024-65535 (ohne 7443 und 17581)
        Gib einen Port zwischen 1024 und 65535 ein (nicht 7443 oder 17581).
        Meine Geräte
        Suche nach anderen Geräten…
        Noch keine anderen Geräte
        Öffne TailRemote auf einem anderen Computer oder scanne oben den QR-Code.
        Steuert diesen Mac
        Online
        Offline
        Verbinden
        Verbunden
        Anzeigen
        Fernentsperrung
        Passworteingabe auf dem macOS-Sperrbildschirm erlauben
        Bei Anmeldung öffnen
        OK
        Für KI kopieren
        Kopiert · In KI einfügen
        Aufwecken
        Wird aufgeweckt…
        Kein LAN-Relay
        Aufwecken fehlgeschlagen
        gerade eben
        vor {n} Min.
        vor {n} Std.
        vor {n} T.
        Token
        kein
        Klicken, um ein eigenes Zugriffstoken festzulegen
        Zugriffstoken
        MYROOM24
        6-32 Buchstaben oder Ziffern · ein gesetztes Token wird fixiert
        Verwende 6-32 Buchstaben oder Ziffern. Ein 6-stelliges Token darf kein O, I oder L enthalten.
        Token fixieren
        Fixiert
        Token behalten, wenn das Direktnetzwerk aus- und wieder eingeschaltet wird
        Token fixiert · wird nach dem Einschalten weiterverwendet · klicken zum Lösen
        Fixierung lösen, um ein neues Token zu erzeugen
        Version {version} · dieser Build aktualisiert sich nie selbst
        Code
        Der 6-stellige Code wechselt alle {period} s.
        Klicken, um den Code zu kopieren.
        Code kopieren
        Adresse kopieren
        2-Schritt-Code
        Besucher melden sich mit einem 6-stelligen Code aus dem QR-Code an.
        Mit Authenticator-App scannen
        """),
        ("fr", """
        TailRemote · Local
        TailRemote · {count} connecté(s)
        Recherche d’appareils…
        Aucun autre bureau en ligne
        {name} · Contrôle ce Mac
        {name} · Indisponible
        Afficher la fenêtre
        Se connecter à Tailscale
        Quitter TailRemote
        Quitter
        {count} connecté(s)
        Prêt
        À configurer
        Hors ligne
        Autorisations macOS requises
        Enregistrement de l’écran
        Afficher l’écran de ce Mac
        Accessibilité
        Contrôler souris et clavier
        Autoriser
        Autorisé
        Partager ce Mac
        Scannez avec votre téléphone ou copiez le lien
        Connexion à Tailscale…
        Copié
        Copier le lien
        Activez les certificats HTTPS dans la console Tailscale
        Ouvrir la console
        Télécharger Tailscale
        Tailscale n’est pas installé.
        Réseau direct
        Toutes les interfaces actives · choisissez une adresse
        Autoriser aussi Wi-Fi, EasyTier, NetBird ou WireGuard
        Réinitialiser le jeton et déconnecter les navigateurs
        Cliquer pour modifier le port
        Port du réseau direct
        Appliquer
        1024-65535 (hors 7443 et 17581)
        Saisissez un port entre 1024 et 65535 (hors 7443 et 17581).
        Mes appareils
        Recherche d’autres appareils…
        Aucun autre appareil
        Ouvrez TailRemote sur un autre ordinateur ou scannez le QR code ci-dessus.
        Contrôle ce Mac
        En ligne
        Hors ligne
        Se connecter
        Connecté
        Afficher
        Déverrouillage à distance
        Autoriser la saisie du mot de passe à distance sur l’écran verrouillé
        Ouvrir avec la session
        OK
        Copier pour l’IA
        Copié · Coller dans l’IA
        Réveiller
        Réveil en cours…
        Aucun relais LAN
        Échec du réveil
        à l’instant
        il y a {n} min
        il y a {n} h
        il y a {n} j
        Jeton
        aucun
        Cliquer pour définir votre propre jeton
        Jeton d'accès
        MYROOM24
        6 à 32 lettres ou chiffres · un jeton défini est épinglé
        Utilisez 6 à 32 lettres ou chiffres. Un jeton de 6 caractères ne peut pas contenir O, I ou L.
        Épingler le jeton
        Épinglé
        Conserver ce jeton quand le réseau direct est éteint puis rallumé
        Jeton épinglé · réutilisé quand vous le rallumez · cliquer pour libérer
        Libérez le jeton épinglé pour en générer un nouveau
        Version {version} · cette build ne se met jamais à jour seule
        Code
        Le code à 6 chiffres change toutes les {period} s.
        Cliquez pour copier le code.
        Copier le code
        Copier l'adresse
        Code à deux facteurs
        Les visiteurs se connectent avec un code à 6 chiffres généré par le QR code.
        Scanner avec une application d'authentification
        """),
        ("es", """
        TailRemote · Local
        TailRemote · {count} conectado(s)
        Buscando equipos…
        No hay otros escritorios en línea
        {name} · Controlando este Mac
        {name} · No disponible
        Mostrar ventana
        Conectar a Tailscale
        Salir de TailRemote
        Salir
        {count} conectado(s)
        Listo
        Sin configurar
        Sin conexión
        Se requieren permisos de macOS
        Grabación de pantalla
        Ver la pantalla de este Mac
        Accesibilidad
        Controlar ratón y teclado
        Permitir
        Permitido
        Compartir este Mac
        Escanea con tu teléfono o copia el enlace
        Conectando a Tailscale…
        Copiado
        Copiar enlace
        Activa los certificados HTTPS en la consola de Tailscale
        Abrir consola
        Descargar Tailscale
        Tailscale no está instalado.
        Red directa
        Todas las interfaces activas · elige una dirección
        Permitir también Wi-Fi, EasyTier, NetBird o WireGuard
        Restablecer token y cerrar sesiones activas
        Haz clic para cambiar el puerto
        Puerto de red directa
        Aplicar
        1024-65535 (excepto 7443 y 17581)
        Introduce un puerto entre 1024 y 65535 (excepto 7443 y 17581).
        Mis dispositivos
        Buscando otros dispositivos…
        Aún no hay otros dispositivos
        Abre TailRemote en otro equipo o escanea el código QR de arriba con tu teléfono.
        Controlando este Mac
        En línea
        Sin conexión
        Conectar
        Conectado
        Mostrar
        Desbloqueo remoto
        Permitir escribir la contraseña a distancia en la pantalla de bloqueo de macOS
        Abrir al iniciar sesión
        Aceptar
        Copiar para IA
        Copiado · Pegar en IA
        Despertar
        Despertando…
        Sin relay LAN
        Error al despertar
        ahora mismo
        hace {n} min
        hace {n} h
        hace {n} d
        Token
        sin token
        Haz clic para definir tu propio token
        Token de acceso
        MYROOM24
        6-32 letras o dígitos · al definir un token queda fijado
        Usa 6-32 letras o dígitos. Un token de 6 caracteres no puede llevar O, I ni L.
        Fijar token
        Fijado
        Mantén este token al apagar y encender la red directa
        Token fijado · se reutiliza al volver a activarlo · haz clic para liberarlo
        Libera el token fijado para generar uno nuevo
        Versión {version} · esta versión nunca se actualiza sola
        Código
        El código de 6 dígitos cambia cada {period} s.
        Haz clic para copiar el código.
        Copiar código
        Copiar dirección
        Código en dos pasos
        Los visitantes inician sesión con un código de 6 dígitos generado desde el código QR.
        Escanear con una app de autenticación
        """),
        ("pt", """
        TailRemote · Local
        TailRemote · {count} conectado(s)
        Procurando computadores…
        Nenhum outro desktop online
        {name} · Controlando este Mac
        {name} · Indisponível
        Mostrar janela
        Conectar ao Tailscale
        Encerrar TailRemote
        Sair
        {count} conectado(s)
        Pronto
        Configurar
        Offline
        Permissões do macOS necessárias
        Gravação de Tela
        Ver a tela deste Mac
        Acessibilidade
        Controlar mouse e teclado
        Permitir
        Permitido
        Compartilhar este Mac
        Escaneie com seu celular ou copie o link
        Conectando ao Tailscale…
        Copiado
        Copiar link
        Ative os certificados HTTPS no console do Tailscale
        Abrir console
        Baixar Tailscale
        O Tailscale não está instalado.
        Rede direta
        Todas as interfaces ativas · escolha um endereço
        Permitir também Wi-Fi, EasyTier, NetBird ou WireGuard
        Redefinir token de acesso e desconectar navegadores
        Clique para alterar a porta
        Porta de rede direta
        Aplicar
        1024-65535 (exceto 7443 e 17581)
        Digite uma porta entre 1024 e 65535 (exceto 7443 e 17581).
        Meus dispositivos
        Procurando outros dispositivos…
        Ainda não há outros dispositivos
        Abra o TailRemote em outro computador para conectar com um clique, ou escaneie o código QR acima.
        Controlando este Mac
        Online
        Offline
        Conectar
        Conectado
        Mostrar
        Desbloqueio remoto
        Permitir digitar sua senha na tela bloqueada do macOS
        Abrir ao iniciar sessão
        OK
        Copiar para IA
        Copiado · Cole na IA
        Acordar
        Acordando…
        Sem relay LAN
        Falha ao acordar
        agora
        há {n} min
        há {n} h
        há {n} d
        Token
        sem token
        Clique para definir o seu próprio token
        Token de acesso
        MYROOM24
        6-32 letras ou dígitos · definir um token fixa ele
        Use 6-32 letras ou dígitos. Um token de 6 caracteres não pode conter O, I ou L.
        Fixar token
        Fixado
        Manter este token ao desligar e ligar a rede direta
        Token fixado · reutilizado ao reativar · clique para liberar
        Liberte o token fixado para gerar um novo
        Versão {version} · esta versão nunca se atualiza sozinha
        Código
        O código de 6 dígitos muda a cada {period} s.
        Clique para copiar o código.
        Copiar código
        Copiar endereço
        Código em duas etapas
        Os visitantes entram com um código de 6 dígitos gerado pelo código QR.
        Escanear com um app de autenticação
        """),
    ]
}
