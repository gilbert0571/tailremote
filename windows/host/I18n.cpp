#include "I18n.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>

namespace tv::i18n {
namespace {

constexpr int kLangCount = 9;
constexpr size_t kKeyCount = static_cast<size_t>(Key::Count);
constexpr size_t kLocalizedCount = static_cast<size_t>(Key::DirectStatusNoInterface);

constexpr std::array<const char*, kLangCount> kLangCodes = {
    "en", "zh-Hans", "zh-Hant", "ja", "ko", "de", "fr", "es", "pt"
};

int langIndex(std::string_view code) {
    for (int i = 0; i < kLangCount; ++i) {
        if (code == kLangCodes[i]) return i;
    }
    return 0;
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

const char* matchLangTag(std::string_view lower, bool includeUnderscore) {
    if (lower.starts_with("zh-hant") || lower.starts_with("zh-tw") ||
        lower.starts_with("zh-hk") || lower.starts_with("zh-mo") ||
        (includeUnderscore && (lower.starts_with("zh_hant") || lower.starts_with("zh_tw") || lower.starts_with("zh_hk"))))
        return "zh-Hant";
    if (lower.starts_with("zh")) return "zh-Hans";
    if (lower.starts_with("ja")) return "ja";
    if (lower.starts_with("ko")) return "ko";
    if (lower.starts_with("de")) return "de";
    if (lower.starts_with("fr")) return "fr";
    if (lower.starts_with("es")) return "es";
    if (lower.starts_with("pt")) return "pt";
    if (lower.starts_with("en")) return "en";
    return nullptr;
}

constexpr char kEnBlob[] =
    "TailRemote\0"
    "Open TailRemote\0"
    "Update Available (v{version})…\0"
    "Quit\0"
    "Starting…\0"
    "Offline\0"
    "No display\0"
    "Ready\0"
    "{n} connected\0"
    "Share This PC\0"
    "This PC\0"
    "Starting the Windows host…\0"
    "Waiting for the Windows host…\0"
    "Scan with your phone, or copy the link\0"
    "Connecting to Tailscale…\0"
    "Connect or enable a display to share this PC.\0"
    "Copy Link\0"
    "Copied\0"
    "Direct Network\0"
    "Also allow Wi-Fi, EasyTier, NetBird, or WireGuard\0"
    "All interfaces active · choose an address to share\0"
    "Click to change port\0"
    "Direct Network Port\0"
    "1024–65535 (excluding 7443 and 17581)\0"
    "Apply\0"
    "Reset share link and passcode\0"
    "Port must be between 1024 and 65535 (excluding 7443 and 17581).\0"
    "My Devices\0"
    "Looking for devices…\0"
    "No other devices yet. Open TailRemote on another computer.\0"
    "Online\0"
    "Last seen online\0"
    "Connect\0"
    "Connected\0"
    "Controlling this PC\0"
    "Show\0"
    "Connect to {name}, online\0"
    "Connect to {name}, last seen online\0"
    "Remote unlock\0"
    "Allow streaming and unlocking the Windows lock screen and UAC prompts\0"
    "Launch at login\0"
    "Follow System\0"
    "Check for Updates…\0"
    "Update Available\0"
    "You're Up to Date\0"
    "TailRemote {version} is currently the latest version.\0"
    "Downloading update…\0"
    "Verifying update…\0"
    "Installing update…\0" "Update Now\0" "Later\0"
    "Add Virtual Display\0"
    "Remove Virtual Display\0"
    "Install Virtual Display\0"
    "Install the free virtual display component to create a screen matched to your remote device.\0"
    "Install\0"
    "Cancel\0"
    "Downloading Virtual Display Driver…\0"
    "Verifying download…\0"
    "Installing driver (approve UAC prompt)…\0"
    "Fast, private remote desktop for Windows\0"
    "Allow remote unlock & UAC control (Recommended)\0"
    "Create desktop shortcut\0"
    "Change…\0"
    "Privacy & Terms\0"
    "Install\0"
    "Installing TailRemote…\0"
    "TailRemote is installed\0"
    "Open TailRemote\0"
    "Uninstall TailRemote\0"
    "Remove TailRemote, its background service, and firewall rule from this PC.\0"
    "Uninstall\0"
    "Removing TailRemote…\0"
    "TailRemote has been removed.\0"
    "Close\0"
    "Enable HTTPS Certificates in Tailscale Admin\0"
    "Open Console\0"
    "Copy for AI\0"
    "Copied · Paste to AI\0"
    "Offline\0"
    "Wake\0"
    "Wake packet sent via {host}\0"
    "No LAN relay\0"
    "Wake failed\0"
    "just now\0"
    "{n}m ago\0"
    "{n}h ago\0"
    "{n}d ago\0"
    "Token\0"
    "none\0"
    "Click to set your own access token\0"
    "Access Token\0"
    "MYROOM24\0"
    "6-32 letters or digits · a token you set becomes fixed\0"
    "Use 6-32 letters or digits. A 6-character token cannot contain O, I, or L.\0"
    "Fix token\0"
    "Fixed\0"
    "Keep this access token when Direct Network is turned off and on again\0"
    "Token fixed · reused when you turn Direct Network back on · click to release\0"
    "Release the fixed token to generate a new one\0"
    "Enabled, but no active network connection was found.\0"
    "Could not load devices. Press F5 to try again.\0"
    "The clipboard is busy. Please try again.\0"
    "Could not open the default browser.\0"
    "Could not update launch at login. Check the host and try again.\0"
    "Could not enable Remote unlock. Approve the administrator prompt and try again.\0"
    "Could not disable Remote unlock. Approve the administrator prompt and try again.\0"
    "Update Check Failed\0"
    "Could not check for updates: {error}\0"
    "Virtual Display Error\0"
    "Could not set up virtual display: {error}\0"
    "Direct network couldn’t start on this port.\0"
    "Tailscale connection hit an unexpected issue.\0"
    "Two-step verification\0"
    "On\0"
    "Off\0"
    "Viewers sign in with a 6-digit code generated from the QR code\0"
    "Two-step verification is off · viewers enter the fixed token\0";

constexpr char kZhHansBlob[] =
    "TailRemote\0"
    "打开 TailRemote\0"
    "发现新版本 (v{version})…\0"
    "退出\0"
    "正在启动…\0"
    "离线\0"
    "无显示器\0"
    "就绪\0"
    "{n} 个连接\0"
    "共享此电脑\0"
    "此电脑\0"
    "正在启动 Windows 远程服务…\0"
    "正在等待 Windows 远程服务…\0"
    "使用手机扫码，或复制链接\0"
    "正在连接 Tailscale…\0"
    "请连接或启用显示器，才能共享此电脑。\0"
    "复制链接\0"
    "已复制\0"
    "直连网络\0"
    "同时支持 Wi-Fi、EasyTier、NetBird 或 WireGuard\0"
    "所有网络已就绪 · 选择要共享的地址\0"
    "点击修改端口\0"
    "直连网络端口\0"
    "1024–65535（不含 7443 和 17581）\0"
    "应用\0"
    "重置分享链接和口令\0"
    "端口必须在 1024 到 65535 之间（不能为 7443 或 17581）。\0"
    "我的设备\0"
    "正在查找设备…\0"
    "暂无其他设备。请在另一台电脑上打开 TailRemote。\0"
    "在线\0"
    "最近在线\0"
    "连接\0"
    "已连接\0"
    "正在控制此电脑\0"
    "切换\0"
    "连接到 {name}，在线\0"
    "连接到 {name}，最近在线\0"
    "远程解锁\0"
    "允许在 Windows 锁屏和管理员权限弹窗 (UAC) 中显示画面并操作\0"
    "开机自启\0"
    "跟随系统\0"
    "检查更新…\0"
    "发现新版本\0"
    "已是最新版本\0"
    "当前 TailRemote {version} 已是最新版本。\0"
    "正在下载更新…\0"
    "正在校验更新…\0"
    "正在安装更新…\0" "立即更新\0" "稍后\0"
    "添加虚拟显示器\0"
    "移除虚拟显示器\0"
    "安装虚拟显示器\0"
    "安装免费的虚拟显示器组件，创建与控制端屏幕 1:1 匹配的虚拟显示器。\0"
    "立即安装\0"
    "取消\0"
    "正在下载虚拟显示器驱动…\0"
    "正在校验下载文件…\0"
    "正在安装驱动（请允许管理员权限请求）…\0"
    "轻量、私密的 Windows 远程桌面\0"
    "允许远程解锁与管理员弹窗操作（推荐）\0"
    "创建桌面快捷方式\0"
    "更改…\0"
    "隐私与条款\0"
    "立即安装\0"
    "正在安装 TailRemote…\0"
    "TailRemote 安装完成\0"
    "打开 TailRemote\0"
    "卸载 TailRemote\0"
    "从此电脑移除 TailRemote 及其后台服务与防火墙规则。\0"
    "卸载\0"
    "正在卸载 TailRemote…\0"
    "TailRemote 已卸载。\0"
    "关闭\0"
    "请在 Tailscale 控制台开启 HTTPS 证书\0"
    "打开控制台\0"
    "复制给 AI 排错\0"
    "已复制 · 粘贴给 AI\0"
    "离线\0"
    "唤醒\0"
    "已通过 {host} 发送唤醒包\0"
    "无局域网中继\0"
    "唤醒失败\0"
    "刚刚\0"
    "{n} 分钟前\0"
    "{n} 小时前\0"
    "{n} 天前\0"
    "口令\0"
    "未设置\0"
    "点击自定义访问口令\0"
    "访问口令\0"
    "MYROOM24\0"
    "6-32 位字母或数字 · 手动设置口令后会自动固定\0"
    "请输入 6-32 位字母或数字；6 位口令不能包含 O、I、L。\0"
    "固定口令\0"
    "已固定\0"
    "固定后，关闭再打开直连网络仍使用当前口令\0"
    "口令已固定，关闭再打开都会沿用 · 点击解除固定\0"
    "解除固定后才能生成新口令\0"
    "两步验证\0"
    "已开启\0"
    "已关闭\0"
    "访客使用扫码生成的 6 位验证码登录\0"
    "两步验证已关闭 · 访客直接输入固定口令\0";

constexpr char kZhHantBlob[] =
    "TailRemote\0"
    "開啟 TailRemote\0"
    "有新版本可用 (v{version})…\0"
    "結束\0"
    "正在啟動…\0"
    "離線\0"
    "無顯示器\0"
    "就緒\0"
    "{n} 個已連線\0"
    "分享此電腦\0"
    "此電腦\0"
    "正在啟動 Windows 主機…\0"
    "正在等待 Windows 主機…\0"
    "使用手機掃描 QR 碼，或複製連結\0"
    "正在連線到 Tailscale…\0"
    "請連接或啟用顯示器以分享此電腦。\0"
    "複製連結\0"
    "已複製\0"
    "直連網路\0"
    "也支援 Wi-Fi、EasyTier、NetBird 或 WireGuard\0"
    "所有網路介面皆已啟用 · 選擇要分享的位址\0"
    "點擊修改連接埠\0"
    "直連網路連接埠\0"
    "1024–65535（不含 7443 與 17581）\0"
    "套用\0"
    "重設分享連結與密碼\0"
    "連接埠必須介於 1024 與 65535 之間（不含 7443 與 17581）。\0"
    "我的裝置\0"
    "正在尋找裝置…\0"
    "尚無其他裝置。請在另一部電腦上開啟 TailRemote。\0"
    "線上\0"
    "上次線上\0"
    "連線\0"
    "已連線\0"
    "正在控制此電腦\0"
    "切換\0"
    "連線至 {name}，線上\0"
    "連線至 {name}，上次線上\0"
    "遠端解鎖\0"
    "允許在 Windows 鎖定畫面與 UAC 提示中串流並解鎖\0"
    "登入時啟動\0"
    "依系統設定\0"
    "檢查更新…\0"
    "有可用更新\0"
    "已是最新版本\0"
    "目前的 TailRemote {version} 已是最新版本。\0"
    "正在下載更新…\0"
    "正在驗證更新…\0"
    "正在安裝更新…\0" "立即更新\0" "稍後\0"
    "新增虛擬顯示器\0"
    "移除虛擬顯示器\0"
    "安裝虛擬顯示器\0"
    "安裝免費的虛擬顯示器元件，即可建立與遠端螢幕 1:1 相符的虛擬顯示器。\0"
    "立即安裝\0"
    "取消\0"
    "正在下載虛擬顯示器驅動程式…\0"
    "正在驗證下載檔案…\0"
    "正在安裝驅動程式（請核准系統管理員提示）…\0"
    "輕量、私密的 Windows 遠端桌面\0"
    "允許遠端解鎖與 UAC 控制（建議）\0"
    "建立桌面捷徑\0"
    "變更…\0"
    "隱私與條款\0"
    "立即安裝\0"
    "正在安裝 TailRemote…\0"
    "TailRemote 安裝完成\0"
    "開啟 TailRemote\0"
    "解除安裝 TailRemote\0"
    "從此電腦移除 TailRemote 及其背景服務與防火牆規則。\0"
    "解除安裝\0"
    "正在移除 TailRemote…\0"
    "TailRemote 已移除完成。\0"
    "關閉\0"
    "請在 Tailscale 管理主控台開啟 HTTPS 憑證\0"
    "開啟主控台\0"
    "複製給 AI 診斷\0"
    "已複製 · 貼給 AI\0"
    "離線\0"
    "喚醒\0"
    "已透過 {host} 傳送喚醒封包\0"
    "無同區網中繼\0"
    "喚醒失敗\0"
    "剛剛\0"
    "{n} 分鐘前\0"
    "{n} 小時前\0"
    "{n} 天前\0"
    "權杖\0"
    "未設定\0"
    "點擊自訂存取權杖\0"
    "存取權杖\0"
    "MYROOM24\0"
    "6-32 個字母或數字 · 手動設定權杖後會自動固定\0"
    "請輸入 6-32 個字母或數字；6 字權杖不可包含 O、I、L。\0"
    "固定權杖\0"
    "已固定\0"
    "固定後，關閉再開啟直連網路仍使用目前權杖\0"
    "權杖已固定，關閉再開啟都會沿用 · 點擊解除固定\0"
    "解除固定後才能產生新權杖\0"
    "兩步驟驗證\0"
    "已開啟\0"
    "已關閉\0"
    "訪客使用掃碼產生的 6 位驗證碼登入\0"
    "兩步驟驗證已關閉 · 訪客直接輸入固定權杖\0";

constexpr char kJaBlob[] =
    "TailRemote\0"
    "TailRemote を開く\0"
    "アップデートあり (v{version})…\0"
    "終了\0"
    "起動中…\0"
    "オフライン\0"
    "ディスプレイなし\0"
    "準備完了\0"
    "{n} 台接続中\0"
    "この PC を共有\0"
    "この PC\0"
    "Windows ホストを起動中…\0"
    "Windows ホストを待機中…\0"
    "スマホでスキャンするかリンクをコピー\0"
    "Tailscale に接続中…\0"
    "この PC を共有するにはディスプレイを接続または有効にしてください。\0"
    "リンクをコピー\0"
    "コピー済み\0"
    "ダイレクト接続\0"
    "Wi-Fi・EasyTier・NetBird・WireGuard でも接続可能\0"
    "全インターフェース有効 · 共有するアドレスを選択\0"
    "クリックしてポートを変更\0"
    "ダイレクト接続ポート\0"
    "1024〜65535（7443 と 17581 を除く）\0"
    "適用\0"
    "共有リンクとパスコードを再生成\0"
    "ポートは 1024〜65535 の範囲で指定してください（7443 と 17581 を除く）。\0"
    "マイデバイス\0"
    "デバイスを検索中…\0"
    "他のデバイスがありません。別の PC で TailRemote を開いてください。\0"
    "オンライン\0"
    "直近でオンライン\0"
    "接続\0"
    "接続済み\0"
    "この PC を操作中\0"
    "表示\0"
    "{name} に接続、オンライン\0"
    "{name} に接続、直近でオンライン\0"
    "リモートロック解除\0"
    "Windows ロック画面および UAC 画面の表示・操作とロック解除を許可\0"
    "サインイン時に起動\0"
    "システム言語\0"
    "アップデートを確認…\0"
    "アップデートがあります\0"
    "最新バージョンです\0"
    "TailRemote {version} は最新バージョンです。\0"
    "アップデートをダウンロード中…\0"
    "アップデートを検証中…\0"
    "アップデートをインストール中…\0" "今すぐアップデート\0" "後で\0"
    "仮想ディスプレイを追加\0"
    "仮想ディスプレイを削除\0"
    "仮想ディスプレイをインストール\0"
    "無料の仮想ディスプレイドライバーを導入し、接続先デバイスの解像度に合わせた仮想画面を作成します。\0"
    "インストール\0"
    "キャンセル\0"
    "ドライバーをダウンロード中…\0"
    "ダウンロードを検証中…\0"
    "ドライバーをインストール中（管理者確認を許可してください）…\0"
    "Windows 向けの高速でプライベートなリモートデスクトップ\0"
    "リモートロック解除と UAC 操作を許可（推奨）\0"
    "デスクトップにショートカットを作成\0"
    "変更…\0"
    "プライバシーと規約\0"
    "インストール\0"
    "TailRemote をインストール中…\0"
    "TailRemote をインストールしました\0"
    "TailRemote を開く\0"
    "TailRemote をアンインストール\0"
    "TailRemote、バックグラウンドサービス、ファイアウォール規則を削除します。\0"
    "アンインストール\0"
    "TailRemote を削除中…\0"
    "TailRemote を削除しました。\0"
    "閉じる\0"
    "Tailscale 管理画面で HTTPS 証明書を有効にしてください\0"
    "管理画面を開く\0"
    "AI 診断用にコピー\0"
    "コピー済み · AI に貼り付け\0"
    "オフライン\0"
    "スリープ解除\0"
    "{host} 経由で起動パケットを送信しました\0"
    "LAN 中継なし\0"
    "スリープ解除に失敗\0"
    "たった今\0"
    "{n}分前\0"
    "{n}時間前\0"
    "{n}日前\0"
    "トークン\0"
    "未設定\0"
    "クリックしてアクセストークンを設定\0"
    "アクセストークン\0"
    "MYROOM24\0"
    "6〜32 文字の英数字 · 手動で設定すると固定されます\0"
    "6〜32 文字の英数字を使ってください。6 文字のトークンに O、I、L は使えません。\0"
    "トークンを固定\0"
    "固定済み\0"
    "固定すると接続を切り替えても同じトークンを使い続けます\0"
    "トークンは固定中 · 再度オンにしてもそのまま利用できます · クリックで解除\0"
    "固定を解除すると新しいトークンを作成できます\0"
    "二段階認証\0"
    "オン\0"
    "オフ\0"
    "閲覧者は QR コードから生成される 6 桁のコードでサインインします\0"
    "二段階認証はオフ · 閲覧者は固定のトークンを入力します\0";

constexpr char kKoBlob[] =
    "TailRemote\0"
    "TailRemote 열기\0"
    "업데이트 가능 (v{version})…\0"
    "종료\0"
    "시작 중…\0"
    "오프라인\0"
    "디스플레이 없음\0"
    "준비됨\0"
    "{n}개 연결됨\0"
    "이 PC 공유\0"
    "이 PC\0"
    "Windows 호스트 시작 중…\0"
    "Windows 호스트 대기 중…\0"
    "휴대폰으로 스캔하거나 링크 복사\0"
    "Tailscale에 연결 중…\0"
    "이 PC를 공유하려면 디스플레이를 연결하거나 활성화하세요.\0"
    "링크 복사\0"
    "복사됨\0"
    "직접 연결\0"
    "Wi-Fi, EasyTier, NetBird, WireGuard 연결도 허용\0"
    "모든 네트워크 활성 · 공유할 주소 선택\0"
    "클릭하여 포트 변경\0"
    "직접 연결 포트\0"
    "1024–65535 (7443, 17581 제외)\0"
    "적용\0"
    "공유 링크 및 암호 재설정\0"
    "포트는 1024~65535 사이여야 합니다(7443 및 17581 제외).\0"
    "내 기기\0"
    "기기 검색 중…\0"
    "다른 기기가 없습니다. 다른 컴퓨터에서 TailRemote를 실행하세요.\0"
    "온라인\0"
    "최근 온라인\0"
    "연결\0"
    "연결됨\0"
    "이 PC 제어 중\0"
    "전환\0"
    "{name}에 연결, 온라인\0"
    "{name}에 연결, 최근 온라인\0"
    "원격 잠금 해제\0"
    "Windows 잠금 화면과 UAC 창에서 화면 표시 및 잠금 해제 허용\0"
    "로그인 시 실행\0"
    "시스템 기본값\0"
    "업데이트 확인…\0"
    "새 업데이트 있음\0"
    "최신 버전입니다\0"
    "현재 최신 버전(TailRemote {version})을 사용 중입니다.\0"
    "업데이트 다운로드 중…\0"
    "업데이트 검증 중…\0"
    "업데이트 설치 중…\0" "지금 업데이트\0" "나중에\0"
    "가상 디스플레이 추가\0"
    "가상 디스플레이 제거\0"
    "가상 디스플레이 설치\0"
    "무료 가상 디스플레이 구성 요소를 설치하여 원격 화면에 맞는 가상 화면을 만듭니다.\0"
    "설치\0"
    "취소\0"
    "드라이버 다운로드 중…\0"
    "다운로드 검증 중…\0"
    "드라이버 설치 중(UAC 승인 필요)…\0"
    "Windows용 빠르고 안전한 원격 데스크톱\0"
    "원격 잠금 해제 및 UAC 제어 허용(권장)\0"
    "바탕 화면 바로 가기 만들기\0"
    "변경…\0"
    "개인정보 및 약관\0"
    "설치\0"
    "TailRemote 설치 중…\0"
    "TailRemote가 설치되었습니다\0"
    "TailRemote 열기\0"
    "TailRemote 제거\0"
    "이 PC에서 TailRemote, 백그라운드 서비스 및 방화벽 규칙을 제거합니다.\0"
    "제거\0"
    "TailRemote 제거 중…\0"
    "TailRemote가 제거되었습니다.\0"
    "닫기\0"
    "Tailscale 관리 콘솔에서 HTTPS 인증서를 활성화하세요\0"
    "콘솔 열기\0"
    "AI용으로 복사\0"
    "복사됨 · AI에 붙여넣기\0"
    "오프라인\0"
    "깨우기\0"
    "{host} 경유로 깨우기 패킷을 보냈습니다.\0"
    "동일 LAN 릴레이 없음\0"
    "깨우기 실패\0"
    "방금 전\0"
    "{n}분 전\0"
    "{n}시간 전\0"
    "{n}일 전\0"
    "토큰\0"
    "없음\0"
    "클릭하여 액세스 토큰을 직접 설정\0"
    "액세스 토큰\0"
    "MYROOM24\0"
    "6-32자 영문 대문자와 숫자 · 토큰을 설정하면 고정됩니다\0"
    "6-32자의 영문 대문자와 숫자를 사용하세요. 6자리 토큰에는 O, I, L을 쓸 수 없습니다.\0"
    "토큰 고정\0"
    "고정됨\0"
    "고정하면 연결을 껐다 켜도 같은 토큰을 사용합니다\0"
    "토큰 고정 중 · 다시 켜도 그대로 사용됩니다 · 클릭하여 해제\0"
    "고정을 해제해야 새 토큰을 만들 수 있습니다\0"
    "2단계 인증\0"
    "켜짐\0"
    "꺼짐\0"
    "뷰어는 QR 코드로 생성된 6자리 코드로 로그인합니다\0"
    "2단계 인증이 꺼져 있음 · 뷰어는 고정 토큰을 입력합니다\0";

constexpr char kDeBlob[] =
    "TailRemote\0"
    "TailRemote öffnen\0"
    "Update verfügbar (v{version})…\0"
    "Beenden\0"
    "Startet…\0"
    "Offline\0"
    "Kein Bildschirm\0"
    "Bereit\0"
    "{n} verbunden\0"
    "Diesen PC teilen\0"
    "Dieser PC\0"
    "Windows-Host wird gestartet…\0"
    "Warten auf Windows-Host…\0"
    "Mit dem Smartphone scannen oder Link kopieren\0"
    "Verbindung zu Tailscale…\0"
    "Schließe einen Bildschirm an oder aktiviere ihn, um diesen PC zu teilen.\0"
    "Link kopieren\0"
    "Kopiert\0"
    "Direktes Netzwerk\0"
    "Auch WLAN, EasyTier, NetBird oder WireGuard erlauben\0"
    "Alle Schnittstellen aktiv · Adresse zum Teilen wählen\0"
    "Zum Ändern des Ports klicken\0"
    "Port für direktes Netzwerk\0"
    "1024–65535 (außer 7443 und 17581)\0"
    "Übernehmen\0"
    "Link und Zugriffstoken zurücksetzen\0"
    "Port muss zwischen 1024 und 65535 liegen (außer 7443 und 17581).\0"
    "Meine Geräte\0"
    "Suche nach Geräten…\0"
    "Noch keine weiteren Geräte. Öffne TailRemote auf einem anderen Computer.\0"
    "Online\0"
    "Zuletzt online\0"
    "Verbinden\0"
    "Verbunden\0"
    "Steuert diesen PC\0"
    "Anzeigen\0"
    "Mit {name} verbinden, online\0"
    "Mit {name} verbinden, zuletzt online\0"
    "Fernentsperrung\0"
    "Streaming und Entsperren auf dem Windows-Sperrbildschirm und bei UAC-Abfragen erlauben\0"
    "Mit Windows starten\0"
    "Systemsprache\0"
    "Nach Updates suchen…\0"
    "Update verfügbar\0"
    "Auf dem neuesten Stand\0"
    "TailRemote {version} ist bereits die neueste Version.\0"
    "Update wird heruntergeladen…\0"
    "Update wird überprüft…\0"
    "Update wird installiert…\0" "Jetzt aktualisieren\0" "Später\0"
    "Virtuellen Bildschirm hinzufügen\0"
    "Virtuellen Bildschirm entfernen\0"
    "Virtuellen Bildschirm installieren\0"
    "Installiere die kostenlose Komponente, um einen passenden virtuellen Bildschirm zu erstellen.\0"
    "Installieren\0"
    "Abbrechen\0"
    "Treiber wird heruntergeladen…\0"
    "Download wird geprüft…\0"
    "Treiber wird installiert (UAC-Abfrage bestätigen)…\0"
    "Schneller, privater Remote-Desktop für Windows\0"
    "Fernentsperrung & UAC-Steuerung erlauben (empfohlen)\0"
    "Desktop-Verknüpfung erstellen\0"
    "Ändern…\0"
    "Datenschutz & Nutzungsbedingungen\0"
    "Installieren\0"
    "TailRemote wird installiert…\0"
    "TailRemote wurde installiert\0"
    "TailRemote öffnen\0"
    "TailRemote deinstallieren\0"
    "Entfernt TailRemote, den Hintergrunddienst und die Firewall-Regel von diesem PC.\0"
    "Deinstallieren\0"
    "TailRemote wird entfernt…\0"
    "TailRemote wurde entfernt.\0"
    "Schließen\0"
    "HTTPS-Zertifikate in der Tailscale-Konsole aktivieren\0"
    "Konsole öffnen\0"
    "Für KI kopieren\0"
    "Kopiert · In KI einfügen\0"
    "Offline\0"
    "Aufwecken\0"
    "Wecksignal über {host} gesendet\0"
    "Kein LAN-Relay\0"
    "Aufwecken fehlgeschlagen\0"
    "gerade eben\0"
    "vor {n} Min.\0"
    "vor {n} Std.\0"
    "vor {n} T.\0"
    "Token\0"
    "kein\0"
    "Klicken, um ein eigenes Zugriffstoken festzulegen\0"
    "Zugriffstoken\0"
    "MYROOM24\0"
    "6-32 Buchstaben oder Ziffern · ein gesetztes Token wird fixiert\0"
    "Verwende 6-32 Buchstaben oder Ziffern. Ein 6-stelliges Token darf kein O, I oder L enthalten.\0"
    "Token fixieren\0"
    "Fixiert\0"
    "Token behalten, wenn das Direktnetzwerk aus- und wieder eingeschaltet wird\0"
    "Token fixiert · wird nach dem Einschalten weiterverwendet · klicken zum Lösen\0"
    "Fixierung lösen, um ein neues Token zu erzeugen\0"
    "Bestätigung in zwei Schritten\0"
    "Ein\0"
    "Aus\0"
    "Besucher melden sich mit einem 6-stelligen Code an, der aus dem QR-Code generiert wird\0"
    "Bestätigung in zwei Schritten ist aus · Besucher geben den festen Token ein\0";

constexpr char kFrBlob[] =
    "TailRemote\0"
    "Ouvrir TailRemote\0"
    "Mise à jour disponible (v{version})…\0"
    "Quitter\0"
    "Démarrage…\0"
    "Hors ligne\0"
    "Aucun écran\0"
    "Prêt\0"
    "{n} connecté(s)\0"
    "Partager ce PC\0"
    "Ce PC\0"
    "Démarrage de l’hôte Windows…\0"
    "En attente de l’hôte Windows…\0"
    "Scannez avec votre téléphone ou copiez le lien\0"
    "Connexion à Tailscale…\0"
    "Branchez ou activez un écran pour partager ce PC.\0"
    "Copier le lien\0"
    "Copié\0"
    "Réseau direct\0"
    "Autoriser aussi Wi-Fi, EasyTier, NetBird ou WireGuard\0"
    "Toutes les interfaces actives · choisissez une adresse\0"
    "Cliquer pour modifier le port\0"
    "Port du réseau direct\0"
    "1024–65535 (hors 7443 et 17581)\0"
    "Appliquer\0"
    "Réinitialiser le lien et le code\0"
    "Le port doit être compris entre 1024 et 65535 (hors 7443 et 17581).\0"
    "Mes appareils\0"
    "Recherche d’appareils…\0"
    "Aucun autre appareil. Ouvrez TailRemote sur un autre ordinateur.\0"
    "En ligne\0"
    "Vu récemment\0"
    "Se connecter\0"
    "Connecté\0"
    "Contrôle ce PC\0"
    "Afficher\0"
    "Se connecter à {name}, en ligne\0"
    "Se connecter à {name}, vu récemment\0"
    "Déverr. à distance\0"
    "Autoriser l’affichage et le déverrouillage sur l’écran de verrouillage Windows et les demandes UAC\0"
    "Lancer au démarrage\0"
    "Langue du système\0"
    "Rechercher des mises à jour…\0"
    "Mise à jour disponible\0"
    "Vous êtes à jour\0"
    "TailRemote {version} est déjà la dernière version.\0"
    "Téléchargement de la mise à jour…\0"
    "Vérification de la mise à jour…\0"
    "Installation de la mise à jour…\0" "Mettre à jour\0" "Plus tard\0"
    "Ajouter un écran virtuel\0"
    "Supprimer l’écran virtuel\0"
    "Installer l’écran virtuel\0"
    "Installez le composant gratuit pour créer un écran virtuel adapté à votre appareil.\0"
    "Installer\0"
    "Annuler\0"
    "Téléchargement du pilote…\0"
    "Vérification du téléchargement…\0"
    "Installation du pilote (validez la demande UAC)…\0"
    "Bureau à distance rapide et privé pour Windows\0"
    "Autoriser le déverrouillage à distance et le contrôle UAC (recommandé)\0"
    "Créer un raccourci sur le Bureau\0"
    "Modifier…\0"
    "Confidentialité et conditions\0"
    "Installer\0"
    "Installation de TailRemote…\0"
    "TailRemote est installé\0"
    "Ouvrir TailRemote\0"
    "Désinstaller TailRemote\0"
    "Supprime TailRemote, son service en arrière-plan et sa règle de pare-feu.\0"
    "Désinstaller\0"
    "Suppression de TailRemote…\0"
    "TailRemote a été supprimé.\0"
    "Fermer\0"
    "Activez les certificats HTTPS dans la console Tailscale\0"
    "Ouvrir la console\0"
    "Copier pour l’IA\0"
    "Copié · Coller dans l’IA\0"
    "Hors ligne\0"
    "Réveiller\0"
    "Signal de réveil envoyé via {host}\0"
    "Aucun relais LAN\0"
    "Échec du réveil\0"
    "à l’instant\0"
    "il y a {n} min\0"
    "il y a {n} h\0"
    "il y a {n} j\0"
    "Jeton\0"
    "aucun\0"
    "Cliquer pour définir votre propre jeton\0"
    "Jeton d'accès\0"
    "MYROOM24\0"
    "6 à 32 lettres ou chiffres · un jeton défini est épinglé\0"
    "Utilisez 6 à 32 lettres ou chiffres. Un jeton de 6 caractères ne peut pas contenir O, I ou L.\0"
    "Épingler le jeton\0"
    "Épinglé\0"
    "Conserver ce jeton quand le réseau direct est éteint puis rallumé\0"
    "Jeton épinglé · réutilisé quand vous le rallumez · cliquer pour libérer\0"
    "Libérez le jeton épinglé pour en générer un nouveau\0"
    "Vérification en deux étapes\0"
    "Activée\0"
    "Désactivée\0"
    "Les visiteurs se connectent avec un code à 6 chiffres généré depuis le QR code\0"
    "Vérification en deux étapes désactivée · les visiteurs saisissent le jeton fixe\0";

constexpr char kEsBlob[] =
    "TailRemote\0"
    "Abrir TailRemote\0"
    "Actualización disponible (v{version})…\0"
    "Salir\0"
    "Iniciando…\0"
    "Sin conexión\0"
    "Sin pantalla\0"
    "Listo\0"
    "{n} conectado(s)\0"
    "Compartir este PC\0"
    "Este PC\0"
    "Iniciando el host de Windows…\0"
    "Esperando al host de Windows…\0"
    "Escanea con tu teléfono o copia el enlace\0"
    "Conectando con Tailscale…\0"
    "Conecta o activa una pantalla para compartir este PC.\0"
    "Copiar enlace\0"
    "Copiado\0"
    "Red directa\0"
    "Permitir también Wi-Fi, EasyTier, NetBird o WireGuard\0"
    "Todas las interfaces activas · elige una dirección\0"
    "Haz clic para cambiar el puerto\0"
    "Puerto de red directa\0"
    "1024–65535 (excepto 7443 y 17581)\0"
    "Aplicar\0"
    "Restablecer enlace y código\0"
    "El puerto debe estar entre 1024 y 65535 (excepto 7443 y 17581).\0"
    "Mis dispositivos\0"
    "Buscando dispositivos…\0"
    "Aún no hay otros dispositivos. Abre TailRemote en otro equipo.\0"
    "En línea\0"
    "Visto recientemente\0"
    "Conectar\0"
    "Conectado\0"
    "Controlando este PC\0"
    "Mostrar\0"
    "Conectar a {name}, en línea\0"
    "Conectar a {name}, visto recientemente\0"
    "Desbloqueo remoto\0"
    "Permitir transmisión y desbloqueo en la pantalla de bloqueo de Windows y avisos UAC\0"
    "Iniciar con Windows\0"
    "Idioma del sistema\0"
    "Buscar actualizaciones…\0"
    "Actualización disponible\0"
    "Estás al día\0"
    "TailRemote {version} es la versión más reciente.\0"
    "Descargando actualización…\0"
    "Verificando actualización…\0"
    "Instalando actualización…\0" "Actualizar ahora\0" "Más tarde\0"
    "Añadir pantalla virtual\0"
    "Quitar pantalla virtual\0"
    "Instalar pantalla virtual\0"
    "Instala el componente gratuito para crear una pantalla virtual adaptada a tu dispositivo.\0"
    "Instalar\0"
    "Cancelar\0"
    "Descargando controlador…\0"
    "Verificando descarga…\0"
    "Instalando controlador (acepta el aviso de UAC)…\0"
    "Escritorio remoto rápido y privado para Windows\0"
    "Permitir desbloqueo remoto y control de UAC (recomendado)\0"
    "Crear acceso directo en el escritorio\0"
    "Cambiar…\0"
    "Privacidad y términos\0"
    "Instalar\0"
    "Instalando TailRemote…\0"
    "TailRemote se ha instalado\0"
    "Abrir TailRemote\0"
    "Desinstalar TailRemote\0"
    "Elimina TailRemote, su servicio en segundo plano y su regla de firewall.\0"
    "Desinstalar\0"
    "Eliminando TailRemote…\0"
    "TailRemote se ha eliminado.\0"
    "Cerrar\0"
    "Activa los certificados HTTPS en la consola de Tailscale\0"
    "Abrir consola\0"
    "Copiar para IA\0"
    "Copiado · Pegar en IA\0"
    "Sin conexión\0"
    "Despertar\0"
    "Paquete de activación enviado vía {host}\0"
    "Sin relay LAN\0"
    "Error al despertar\0"
    "ahora mismo\0"
    "hace {n} min\0"
    "hace {n} h\0"
    "hace {n} d\0"
    "Token\0"
    "sin token\0"
    "Haz clic para definir tu propio token\0"
    "Token de acceso\0"
    "MYROOM24\0"
    "6-32 letras o dígitos · al definir un token queda fijado\0"
    "Usa 6-32 letras o dígitos. Un token de 6 caracteres no puede llevar O, I ni L.\0"
    "Fijar token\0"
    "Fijado\0"
    "Mantén este token al apagar y encender la red directa\0"
    "Token fijado · se reutiliza al volver a activarlo · haz clic para liberarlo\0"
    "Libera el token fijado para generar uno nuevo\0"
    "Verificación en dos pasos\0"
    "Activada\0"
    "Desactivada\0"
    "Los visitantes inician sesión con un código de 6 dígitos generado desde el código QR\0"
    "Verificación en dos pasos desactivada · los visitantes escriben el token fijo\0";

constexpr char kPtBlob[] =
    "TailRemote\0"
    "Abrir TailRemote\0"
    "Atualização disponível (v{version})…\0"
    "Sair\0"
    "Iniciando…\0"
    "Offline\0"
    "Sem tela\0"
    "Pronto\0"
    "{n} conectado(s)\0"
    "Compartilhar este PC\0"
    "Este PC\0"
    "Iniciando o host do Windows…\0"
    "Aguardando o host do Windows…\0"
    "Escaneie com seu celular ou copie o link\0"
    "Conectando ao Tailscale…\0"
    "Conecte ou ative uma tela para compartilhar este PC.\0"
    "Copiar link\0"
    "Copiado\0"
    "Rede direta\0"
    "Permitir também Wi-Fi, EasyTier, NetBird ou WireGuard\0"
    "Todas as interfaces ativas · escolha um endereço\0"
    "Clique para alterar a porta\0"
    "Porta da rede direta\0"
    "1024–65535 (exceto 7443 e 17581)\0"
    "Aplicar\0"
    "Redefinir link e código\0"
    "A porta deve estar entre 1024 e 65535 (exceto 7443 e 17581).\0"
    "Meus dispositivos\0"
    "Procurando dispositivos…\0"
    "Ainda não há outros dispositivos. Abra o TailRemote em outro computador.\0"
    "Online\0"
    "Visto recentemente\0"
    "Conectar\0"
    "Conectado\0"
    "Controlando este PC\0"
    "Mostrar\0"
    "Conectar a {name}, online\0"
    "Conectar a {name}, visto recentemente\0"
    "Desbloqueio remoto\0"
    "Permitir transmissão e desbloqueio na tela de bloqueio do Windows e avisos UAC\0"
    "Iniciar com o Windows\0"
    "Padrão do sistema\0"
    "Verificar atualizações…\0"
    "Atualização disponível\0"
    "Tudo atualizado\0"
    "O TailRemote {version} já é a versão mais recente.\0"
    "Baixando atualização…\0"
    "Verificando atualização…\0"
    "Instalando atualização…\0" "Atualizar agora\0" "Mais tarde\0"
    "Adicionar tela virtual\0"
    "Remover tela virtual\0"
    "Instalar tela virtual\0"
    "Instale o componente gratuito para criar uma tela virtual adaptada ao seu dispositivo.\0"
    "Instalar\0"
    "Cancelar\0"
    "Baixando driver…\0"
    "Verificando download…\0"
    "Instalando driver (aprove o UAC)…\0"
    "Área de trabalho remota rápida e privada para Windows\0"
    "Permitir desbloqueio remoto e controle UAC (Recomendado)\0"
    "Criar atalho na área de trabalho\0"
    "Alterar…\0"
    "Privacidade e termos\0"
    "Instalar\0"
    "Instalando o TailRemote…\0"
    "TailRemote instalado\0"
    "Abrir TailRemote\0"
    "Desinstalar TailRemote\0"
    "Remove o TailRemote, seu serviço em segundo plano e a regra de firewall.\0"
    "Desinstalar\0"
    "Removendo o TailRemote…\0"
    "O TailRemote foi removido.\0"
    "Fechar\0"
    "Ative os certificados HTTPS no console do Tailscale\0"
    "Abrir console\0"
    "Copiar para IA\0"
    "Copiado · Cole na IA\0"
    "Offline\0"
    "Acordar\0"
    "Pacote de ativação enviado via {host}\0"
    "Sem relay LAN\0"
    "Falha ao acordar\0"
    "agora\0"
    "há {n} min\0"
    "há {n} h\0"
    "há {n} d\0"
    "Token\0"
    "sem token\0"
    "Clique para definir o seu próprio token\0"
    "Token de acesso\0"
    "MYROOM24\0"
    "6-32 letras ou dígitos · definir um token fixa ele\0"
    "Use 6-32 letras ou dígitos. Um token de 6 caracteres não pode conter O, I ou L.\0"
    "Fixar token\0"
    "Fixado\0"
    "Manter este token ao desligar e ligar a rede direta\0"
    "Token fixado · reutilizado ao reativar · clique para liberar\0"
    "Liberte o token fixado para gerar um novo\0"
    "Verificação em duas etapas\0"
    "Ativada\0"
    "Desativada\0"
    "Os visitantes entram com um código de 6 dígitos gerado pelo código QR\0"
    "Verificação em duas etapas desativada · os visitantes digitam o token fixo\0";

struct LocaleBlob {
    const char* data;
    uint16_t size;
    uint16_t count;
};

constexpr std::array<LocaleBlob, kLangCount> kBlobs = {{
    {kEnBlob, static_cast<uint16_t>(sizeof(kEnBlob) - 1), static_cast<uint16_t>(kKeyCount)},
    {kZhHansBlob, static_cast<uint16_t>(sizeof(kZhHansBlob) - 1), static_cast<uint16_t>(kLocalizedCount)},
    {kZhHantBlob, static_cast<uint16_t>(sizeof(kZhHantBlob) - 1), static_cast<uint16_t>(kLocalizedCount)},
    {kJaBlob, static_cast<uint16_t>(sizeof(kJaBlob) - 1), static_cast<uint16_t>(kLocalizedCount)},
    {kKoBlob, static_cast<uint16_t>(sizeof(kKoBlob) - 1), static_cast<uint16_t>(kLocalizedCount)},
    {kDeBlob, static_cast<uint16_t>(sizeof(kDeBlob) - 1), static_cast<uint16_t>(kLocalizedCount)},
    {kFrBlob, static_cast<uint16_t>(sizeof(kFrBlob) - 1), static_cast<uint16_t>(kLocalizedCount)},
    {kEsBlob, static_cast<uint16_t>(sizeof(kEsBlob) - 1), static_cast<uint16_t>(kLocalizedCount)},
    {kPtBlob, static_cast<uint16_t>(sizeof(kPtBlob) - 1), static_cast<uint16_t>(kLocalizedCount)},
}};

constexpr bool validateAllBlobs() {
    for (int i = 0; i < kLangCount; ++i) {
        const auto& b = kBlobs[i];
        size_t count = 0;
        size_t pos = 0;
        while (pos < b.size) {
            const size_t start = pos;
            while (pos < b.size && b.data[pos] != '\0') ++pos;
            if (pos >= b.size || pos == start) return false;
            ++count;
            ++pos;
        }
        if (count != b.count) return false;
    }
    return true;
}
static_assert(validateAllBlobs(), "Locale string blob mismatch");

std::string_view lookupBlob(const LocaleBlob& blob, size_t index) {
    if (index >= blob.count) return {};
    const char* p = blob.data;
    const char* end = blob.data + blob.size;
    for (size_t i = 0; i < index; ++i) {
        const void* nul = std::memchr(p, '\0', static_cast<size_t>(end - p));
        if (!nul) return {};
        p = static_cast<const char*>(nul) + 1;
    }
    const void* nul = std::memchr(p, '\0', static_cast<size_t>(end - p));
    if (!nul) return {};
    return std::string_view(p, static_cast<size_t>(static_cast<const char*>(nul) - p));
}

} // namespace

const std::vector<LanguageOption>& allOptions() {
    static const std::vector<LanguageOption> opts = {
        {"system",  L"Follow System"},
        {"en",      L"English"},
        {"zh-Hans", L"简体中文"},
        {"zh-Hant", L"繁體中文"},
        {"ja",      L"日本語"},
        {"ko",      L"한국어"},
        {"de",      L"Deutsch"},
        {"fr",      L"Français"},
        {"es",      L"Español"},
        {"pt",      L"Português"},
    };
    return opts;
}

bool isSupportedLanguage(std::string_view code) {
    for (const char* c : kLangCodes) {
        if (code == c) return true;
    }
    return false;
}

std::string normalizePreference(std::string_view pref) {
    if (pref == "system" || pref.empty()) return "system";
    if (isSupportedLanguage(pref)) return std::string(pref);
    std::string lower = toLowerAscii(pref);
    if (lower == "system") return "system";
    if (const char* matched = matchLangTag(lower, true)) return matched;
    return "system";
}

std::string detectSystemLanguage() {
#ifdef _WIN32
    wchar_t buf[LOCALE_NAME_MAX_LENGTH]{};
    LANGID langId = GetUserDefaultUILanguage();
    if (LCIDToLocaleName(MAKELCID(langId, SORT_DEFAULT), buf, LOCALE_NAME_MAX_LENGTH, 0) > 0) {
        if (const char* matched = matchLangTag(toLowerAscii(toUtf8(buf)), false)) return matched;
    }
    if (GetUserDefaultLocaleName(buf, LOCALE_NAME_MAX_LENGTH) > 0) {
        if (const char* matched = matchLangTag(toLowerAscii(toUtf8(buf)), false)) return matched;
    }
#endif
    return "en";
}

std::string resolveLanguage(std::string_view pref) {
    std::string norm = normalizePreference(pref);
    if (norm == "system") return detectSystemLanguage();
    return norm;
}

std::wstring tr(std::string_view lang, Key key) {
    std::string resolved = (lang == "system" || lang.empty()) ? detectSystemLanguage() : std::string(lang);
    int idx = langIndex(resolved);
    size_t k = static_cast<size_t>(key);
    if (k >= kKeyCount) return {};
    std::string_view s = lookupBlob(kBlobs[idx], k);
    if (s.empty() && idx != 0) s = lookupBlob(kBlobs[0], k);
    return toWide(s);
}

std::wstring format(std::wstring tmpl, std::wstring_view token, std::wstring_view value) {
    size_t pos = 0;
    while ((pos = tmpl.find(token, pos)) != std::wstring::npos) {
        tmpl.replace(pos, token.size(), value);
        pos += value.size();
    }
    return tmpl;
}

std::wstring toWide(std::string_view utf8) {
    if (utf8.empty()) return {};
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring out((std::max)(0, n), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), out.data(), n);
    return out;
#else
    std::wstring out;
    out.reserve(utf8.size());
    for (size_t i = 0; i < utf8.size();) {
        const unsigned char c = static_cast<unsigned char>(utf8[i]);
        uint32_t cp = 0xFFFDu;
        if (c < 0x80u) { cp = c; i += 1; }
        else if ((c & 0xE0u) == 0xC0u && i + 1 < utf8.size()) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu); i += 2;
        } else if ((c & 0xF0u) == 0xE0u && i + 2 < utf8.size()) {
            cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(utf8[i + 2]) & 0x3Fu); i += 3;
        } else if ((c & 0xF8u) == 0xF0u && i + 3 < utf8.size()) {
            cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(utf8[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(utf8[i + 3]) & 0x3Fu); i += 4;
        } else { i += 1; }
        out.push_back(static_cast<wchar_t>(cp));
    }
    return out;
#endif
}

std::string toUtf8(std::wstring_view wide) {
    if (wide.empty()) return {};
#ifdef _WIN32
    int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string out((std::max)(0, n), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), out.data(), n, nullptr, nullptr);
    return out;
#else
    std::string out;
    out.reserve(wide.size());
    for (wchar_t wc : wide) {
        const uint32_t cp = static_cast<uint32_t>(wc);
        if (cp <= 0x7Fu) { out.push_back(static_cast<char>(cp)); }
        else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }
    return out;
#endif
}

} // namespace tv::i18n
