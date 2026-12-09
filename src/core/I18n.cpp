#include "I18n.h"

#include <QLocale>

namespace wayloom {

I18n &I18n::instance() {
    static I18n inst;
    return inst;
}

QVector<LanguageEntry> I18n::supportedLanguages() {
    return {
        {QStringLiteral("auto"),  QStringLiteral("System Default (Auto)")},
        {QStringLiteral("tr"),    QStringLiteral("Türkçe")},
        {QStringLiteral("en"),    QStringLiteral("English")},
        {QStringLiteral("de"),    QStringLiteral("Deutsch")},
        {QStringLiteral("fr"),    QStringLiteral("Français")},
        {QStringLiteral("es"),    QStringLiteral("Español")},
        {QStringLiteral("pt"),    QStringLiteral("Português")},
        {QStringLiteral("ru"),    QStringLiteral("Русский")},
        {QStringLiteral("ja"),    QStringLiteral("日本語")},
        {QStringLiteral("ko"),    QStringLiteral("한국어")},
        {QStringLiteral("zh_CN"), QStringLiteral("简体中文")},
        {QStringLiteral("zh_TW"), QStringLiteral("繁體中文")},
        {QStringLiteral("it"),    QStringLiteral("Italiano")},
        {QStringLiteral("pl"),    QStringLiteral("Polski")},
        {QStringLiteral("uk"),    QStringLiteral("Українська")},
        {QStringLiteral("nl"),    QStringLiteral("Nederlands")},
        {QStringLiteral("ar"),    QStringLiteral("العربية")},
        {QStringLiteral("cs"),    QStringLiteral("Čeština")},
        {QStringLiteral("sv"),    QStringLiteral("Svenska")},
        {QStringLiteral("vi"),    QStringLiteral("Tiếng Việt")},
        {QStringLiteral("th"),    QStringLiteral("ไทย")}
    };
}

I18n::I18n() {
    // Complete English fallback dictionary
    m_en = {
        {"nav.installed", "Installed"},
        {"nav.favorites", "Favorites"},
        {"nav.workshop", "Workshop"},
        {"btn.filters", "Filters"},
        {"btn.add_folder", "+ Folder"},
        {"btn.refresh", "Refresh"},
        {"btn.settings", "Settings"},
        {"btn.apply", "Apply Wallpaper"},
        {"btn.fav_add", "☆ Favorite"},
        {"btn.fav_rem", "★ Favorited"},
        {"btn.open_dir", "Open Folder"},
        {"btn.pause", "Pause"},
        {"btn.resume", "Resume"},
        {"btn.stop_screen", "Stop Monitor"},
        {"btn.reset_filters", "Reset Filters"},
        {"btn.tags_all", "All"},
        {"btn.tags_clear", "Clear"},
        {"btn.ok", "OK"},
        {"btn.cancel", "Cancel"},
        {"lbl.screen", "Monitor:"},
        {"lbl.search", "Search wallpapers..."},
        {"sec.sort", "Sort By"},
        {"sec.age_rating", "Age Rating"},
        {"sec.type", "Type"},
        {"sec.source", "Source"},
        {"sec.tags", "Tags / Categories"},
        {"sec.properties", "Properties"},
        {"sec.custom_props", "Customizable Options"},
        {"sec.presets", "Your Presets"},
        {"age.everyone", "G - Everyone"},
        {"age.questionable", "PG-13 - Questionable"},
        {"age.mature", "R - Mature (18+)"},
        {"type.scene", "Scene"},
        {"type.video", "Video"},
        {"type.web", "Web"},
        {"type.app", "Application"},
        {"src.workshop", "Steam Workshop"},
        {"src.default", "Built-in Presets"},
        {"src.local", "Local Folders"},
        {"sort.title", "Name"},
        {"sort.favorites", "Favorites"},
        {"sort.size", "File Size"},
        {"sort.subscribed", "Subscription Date"},
        {"sort.updated", "Last Updated"},
        {"sort.type", "Type"},
        {"prop.scaling", "Alignment:"},
        {"prop.backend", "Engine:"},
        {"prop.fps", "FPS Limit:"},
        {"prop.speed", "Playback Speed:"},
        {"prop.flip", "Flip Horizontal"},
        {"prop.interactive", "Interactive Mode (Mouse/Keys)"},
        {"prop.mute", "Mute Audio"},
        {"prop.volume", "Volume:"},
        {"prop.reset_props", "Reset Properties"},
        {"prop.copy_json", "Copy JSON"},
        {"prop.scheme_color", "Scheme Color"},
        {"engine.auto", "Auto (Hybrid)"},
        {"engine.proton", "Proton Bridge (GPU)"},
        {"lbl.page", "Page"},
        {"prop.save_preset", "Save Preset"},
        {"prop.load_preset", "Load Preset"},
        {"scale.fill", "Fill (Cover)"},
        {"scale.fit", "Fit (Center)"},
        {"scale.stretch", "Stretch"},
        {"pl.title", "Playlist"},
        {"pl.add", "+ Add"},
        {"pl.play", "▶ Start"},
        {"pl.stop", "■ Stop"},
        {"pl.config", "Configure"},
        {"pl.save", "Save"},
        {"pl.load", "Load"},
        {"pl.clear", "Clear"},
        {"ws.subscribe_steam", "Open & Subscribe in Steam"},
        {"ws.popular", "Popular"},
        {"ws.top_rated", "Top Rated"},
        {"ws.recent", "Most Recent"},
        {"ws.hint", "Subscribe in Steam — newly downloaded Workshop items appear in Installed automatically."},
        {"set.title", "Wayloom — Settings"},
        {"set.tab_perf", "Performance & GPU"},
        {"set.tab_general", "General"},
        {"set.tab_engine", "Proton & Engine"},
        {"set.tab_logs", "Logs"},
        {"set.auto_tune", "Auto-Configure for Hardware"},
        {"set.quality", "Quality Preset:"},
        {"set.gpu_select", "Preferred GPU:"},
        {"set.gpu_auto", "Auto (Prefer Dedicated GPU)"},
        {"set.pause_battery", "On laptop battery:"},
        {"set.pause_fullscreen", "When another app is fullscreen:"},
        {"set.action_keep", "Keep running"},
        {"set.action_pause", "Pause"},
        {"set.action_fps30", "Limit to 30 FPS"},
        {"set.language", "Language:"},
        {"set.autostart", "Start Wayloom automatically on login"},
        {"set.tray", "Minimize to system tray when closed"},
        {"set.headless", "Headless Gamescope isolation (hides Proton window)"},
        {"set.proton", "Proton Runtime:"},
        {"tray.show", "Show Wayloom"},
        {"tray.interactive", "Interactive Mode (Mouse/Keys)"},
        {"tray.pause", "Pause / Resume All"},
        {"tray.next", "Next Playlist Wallpaper"},
        {"tray.stop", "Stop All Wallpapers"},
        {"tray.quit", "Quit"}
    };
    setLanguage(QStringLiteral("auto"));
}

void I18n::setLanguage(const QString &code) {
    m_requestedCode = code.isEmpty() ? QStringLiteral("auto") : code;
    if (m_requestedCode == QLatin1String("auto")) {
        const QString sys = QLocale::system().name(); // e.g. "tr_TR", "zh_CN", "en_US"
        if (sys.startsWith(QLatin1String("zh_TW")) || sys.startsWith(QLatin1String("zh_HK"))) {
            m_resolvedCode = QStringLiteral("zh_TW");
        } else if (sys.startsWith(QLatin1String("zh"))) {
            m_resolvedCode = QStringLiteral("zh_CN");
        } else {
            m_resolvedCode = sys.section(QLatin1Char('_'), 0, 0).toLower();
        }
    } else {
        m_resolvedCode = m_requestedCode;
    }
    loadTable(m_resolvedCode);
}

void I18n::loadTable(const QString &code) {
    m_active = m_en;

    auto apply = [&](const QMap<QString, QString> &overrides) {
        for (auto it = overrides.begin(); it != overrides.end(); ++it) {
            m_active.insert(it.key(), it.value());
        }
    };

    if (code == QLatin1String("tr")) {
        apply({
            {"nav.installed", "Yüklenenler"},
            {"nav.favorites", "Favoriler"},
            {"nav.workshop", "Atölye"},
            {"btn.filters", "Süzgeçler"},
            {"btn.add_folder", "+ Klasör"},
            {"btn.refresh", "Yenile"},
            {"btn.settings", "Ayarlar"},
            {"btn.apply", "Duvar Kağıdını Uygula"},
            {"btn.fav_add", "☆ Favori Ekle"},
            {"btn.fav_rem", "★ Favorilerde"},
            {"btn.open_dir", "Klasörü Aç"},
            {"btn.pause", "Duraklat"},
            {"btn.resume", "Devam Et"},
            {"btn.stop_screen", "Monitörü Durdur"},
            {"btn.reset_filters", "Süzgeçleri Sıfırla"},
            {"btn.tags_all", "Tümü"},
            {"btn.tags_clear", "Boş Bırak"},
            {"btn.ok", "Tamam"},
            {"btn.cancel", "İptal"},
            {"lbl.screen", "Ekran:"},
            {"lbl.search", "Duvar kağıdı ara..."},
            {"sec.sort", "Sırala"},
            {"sec.age_rating", "Yaş Derecelendirmesi"},
            {"sec.type", "Tür"},
            {"sec.source", "Kaynak"},
            {"sec.tags", "Etiketler / Kategoriler"},
            {"sec.properties", "Özellikler"},
            {"sec.custom_props", "Özelleştirilebilir Seçenekler"},
            {"sec.presets", "Ön Ayarlarınız"},
            {"age.everyone", "G - Tüm yaşlar"},
            {"age.questionable", "PG13 - Ebeveyn rehberliği"},
            {"age.mature", "R - Olgun (18+)"},
            {"type.scene", "Sahne"},
            {"type.video", "Video"},
            {"type.web", "Web"},
            {"type.app", "Uygulama"},
            {"src.workshop", "Steam Atölyesi"},
            {"src.default", "Varsayılan"},
            {"src.local", "Yerel Klasörler"},
            {"sort.title", "Ad"},
            {"sort.favorites", "Sık Kullanılan"},
            {"sort.size", "Dosya Boyutu"},
            {"sort.subscribed", "Abonelik Tarihi"},
            {"sort.updated", "Son Güncelleme"},
            {"sort.type", "Tür"},
            {"prop.scaling", "Hizalama:"},
            {"prop.backend", "Motor:"},
            {"prop.fps", "FPS Limiti:"},
            {"prop.speed", "Oynatma Hızı:"},
            {"prop.flip", "Yatay Ters Çevir"},
            {"prop.interactive", "Etkileşimli Mod (Fare/Klavye)"},
            {"prop.mute", "Sesi Kapat"},
            {"prop.volume", "Ses Düzeyi:"},
            {"prop.reset_props", "Sıfırla"},
            {"prop.copy_json", "JSON Kopyala"},
            {"prop.scheme_color", "Şema Rengi"},
            {"engine.auto", "Otomatik (Hibrit)"},
            {"engine.proton", "Proton Köprüsü (GPU)"},
            {"lbl.page", "Sayfa"},
            {"prop.save_preset", "Kaydet"},
            {"prop.load_preset", "Yükle"},
            {"scale.fill", "Kapla (Doldur)"},
            {"scale.fit", "Ortala (Sığdır)"},
            {"scale.stretch", "Uzat"},
            {"pl.title", "Oynatma Listesi"},
            {"pl.add", "+ Duvar Kağıdı Ekle"},
            {"pl.play", "▶ Başlat"},
            {"pl.stop", "■ Durdur"},
            {"pl.config", "Yapılandır"},
            {"pl.save", "Kaydet"},
            {"pl.load", "Yükle"},
            {"pl.clear", "Temizle"},
            {"ws.subscribe_steam", "Steam'de Aç & Abone Ol"},
            {"ws.popular", "Popüler"},
            {"ws.top_rated", "En Beğenilen"},
            {"ws.recent", "En Yeniler"},
            {"ws.hint", "Steam üzerinden abone olduğunuz duvar kağıtları indiğinde otomatik olarak Yüklenenler sekmesine eklenir."},
            {"set.title", "Wayloom — Ayarlar"},
            {"set.tab_perf", "Performans & GPU"},
            {"set.tab_general", "Genel"},
            {"set.tab_engine", "Proton & Motor"},
            {"set.tab_logs", "Loglar"},
            {"set.auto_tune", "Donanıma Göre Otomatik Ayarla"},
            {"set.quality", "Kalite Ön Ayarı:"},
            {"set.gpu_select", "Tercih Edilen GPU:"},
            {"set.gpu_auto", "Otomatik (Harici GPU Tercih Et)"},
            {"set.pause_battery", "Pilden çalışan dizüstü:"},
            {"set.pause_fullscreen", "Tam ekran uygulama varken:"},
            {"set.action_keep", "Çalıştırmaya devam et"},
            {"set.action_pause", "Duraklat"},
            {"set.action_fps30", "30 FPS ile sınırla"},
            {"set.language", "Dil:"},
            {"set.autostart", "Sistem açılışında Wayloom'u otomatik başlat"},
            {"set.tray", "Pencere kapatıldığında sistem tepsisinde çalışmaya devam et"},
            {"set.headless", "Headless Gamescope izolasyonu (Proton penceresini gizler)"},
            {"set.proton", "Proton Sürümü:"},
            {"tray.show", "Wayloom'u Göster"},
            {"tray.interactive", "Etkileşimli Mod (Fare/Klavye)"},
            {"tray.pause", "Tümünü Duraklat / Devam Et"},
            {"tray.next", "Sonraki Oynatma Listesi"},
            {"tray.stop", "Tüm Duvar Kağıtlarını Durdur"},
            {"tray.quit", "Çıkış"}
        });
    } else if (code == QLatin1String("de")) {
        apply({
            {"nav.installed", "Installiert"}, {"nav.favorites", "Favoriten"}, {"nav.workshop", "Workshop"},
            {"btn.filters", "Filter"}, {"btn.refresh", "Aktualisieren"}, {"btn.settings", "Einstellungen"},
            {"btn.apply", "Hintergrund anwenden"}, {"btn.pause", "Pausieren"}, {"btn.resume", "Fortsetzen"},
            {"btn.stop_screen", "Monitor stoppen"}, {"btn.reset_filters", "Filter zurücksetzen"},
            {"sec.sort", "Sortieren"}, {"sec.age_rating", "Altersfreigabe"}, {"sec.type", "Typ"},
            {"sec.tags", "Tags / Kategorien"}, {"sec.properties", "Eigenschaften"},
            {"sec.custom_props", "Anpassbare Optionen"}, {"pl.title", "Wiedergabeliste"},
            {"set.tab_perf", "Leistung & GPU"}, {"set.tab_general", "Allgemein"}, {"set.language", "Sprache:"},
            {"set.auto_tune", "Automatisch für Hardware optimieren"}, {"age.everyone", "G - Alle"},
            {"age.questionable", "PG-13 - Fragwürdig"}, {"age.mature", "R - Erwachsene (18+)"}
        });
    } else if (code == QLatin1String("fr")) {
        apply({
            {"nav.installed", "Installés"}, {"nav.favorites", "Favoris"}, {"nav.workshop", "Workshop"},
            {"btn.filters", "Filtres"}, {"btn.refresh", "Actualiser"}, {"btn.settings", "Paramètres"},
            {"btn.apply", "Appliquer"}, {"btn.pause", "Pause"}, {"btn.resume", "Reprendre"},
            {"btn.stop_screen", "Arrêter l'écran"}, {"btn.reset_filters", "Réinitialiser"},
            {"sec.sort", "Trier par"}, {"sec.age_rating", "Classification"}, {"sec.type", "Type"},
            {"sec.tags", "Étiquettes"}, {"sec.properties", "Propriétés"},
            {"sec.custom_props", "Options personnalisables"}, {"pl.title", "Liste de lecture"},
            {"set.tab_perf", "Performance & GPU"}, {"set.tab_general", "Général"}, {"set.language", "Langue :"},
            {"set.auto_tune", "Configuration automatique"}
        });
    } else if (code == QLatin1String("es")) {
        apply({
            {"nav.installed", "Instalados"}, {"nav.favorites", "Favoritos"}, {"nav.workshop", "Workshop"},
            {"btn.filters", "Filtros"}, {"btn.refresh", "Actualizar"}, {"btn.settings", "Configuración"},
            {"btn.apply", "Aplicar fondo"}, {"btn.pause", "Pausar"}, {"btn.resume", "Reanudar"},
            {"btn.stop_screen", "Detener monitor"}, {"btn.reset_filters", "Restablecer filtros"},
            {"sec.sort", "Ordenar"}, {"sec.age_rating", "Clasificación"}, {"sec.type", "Tipo"},
            {"sec.tags", "Etiquetas"}, {"sec.properties", "Propiedades"},
            {"sec.custom_props", "Opciones personalizables"}, {"pl.title", "Lista de reproducción"},
            {"set.tab_perf", "Rendimiento y GPU"}, {"set.tab_general", "General"}, {"set.language", "Idioma:"},
            {"set.auto_tune", "Ajuste automático"}
        });
    } else if (code == QLatin1String("pt")) {
        apply({
            {"nav.installed", "Instalados"}, {"nav.favorites", "Favoritos"}, {"nav.workshop", "Oficina"},
            {"btn.filters", "Filtros"}, {"btn.refresh", "Atualizar"}, {"btn.settings", "Configurações"},
            {"btn.apply", "Aplicar"}, {"btn.pause", "Pausar"}, {"btn.resume", "Continuar"},
            {"sec.age_rating", "Classificação"}, {"sec.properties", "Propriedades"},
            {"pl.title", "Lista de reprodução"}, {"set.tab_perf", "Desempenho & GPU"},
            {"set.tab_general", "Geral"}, {"set.language", "Idioma:"}, {"set.auto_tune", "Ajuste automático"}
        });
    } else if (code == QLatin1String("ru")) {
        apply({
            {"nav.installed", "Установленные"}, {"nav.favorites", "Избранное"}, {"nav.workshop", "Мастерская"},
            {"btn.filters", "Фильтры"}, {"btn.refresh", "Обновить"}, {"btn.settings", "Настройки"},
            {"btn.apply", "Применить"}, {"btn.pause", "Пауза"}, {"btn.resume", "Продолжить"},
            {"btn.stop_screen", "Остановить монитор"}, {"btn.reset_filters", "Сбросить фильтры"},
            {"sec.sort", "Сортировка"}, {"sec.age_rating", "Возрастной рейтинг"}, {"sec.type", "Тип"},
            {"sec.tags", "Теги / Категории"}, {"sec.properties", "Свойства"},
            {"sec.custom_props", "Настраиваемые параметры"}, {"pl.title", "Плейлист"},
            {"set.tab_perf", "Производительность и GPU"}, {"set.tab_general", "Общие"},
            {"set.language", "Язык:"}, {"set.auto_tune", "Автонастройка под железо"}
        });
    } else if (code == QLatin1String("ja")) {
        apply({
            {"nav.installed", "インストール済み"}, {"nav.favorites", "お気に入り"}, {"nav.workshop", "ワークショップ"},
            {"btn.filters", "フィルター"}, {"btn.refresh", "更新"}, {"btn.settings", "設定"},
            {"btn.apply", "壁紙を適用"}, {"btn.pause", "一時停止"}, {"btn.resume", "再開"},
            {"btn.stop_screen", "モニター停止"}, {"btn.reset_filters", "フィルターをリセット"},
            {"sec.sort", "並び替え"}, {"sec.age_rating", "年齢制限"}, {"sec.type", "タイプ"},
            {"sec.tags", "タグ / カテゴリ"}, {"sec.properties", "プロパティ"},
            {"sec.custom_props", "カスタマイズ設定"}, {"pl.title", "プレイリスト"},
            {"set.tab_perf", "パフォーマンス & GPU"}, {"set.tab_general", "一般"},
            {"set.language", "言語:"}, {"set.auto_tune", "ハードウェア自動最適化"}
        });
    } else if (code == QLatin1String("ko")) {
        apply({
            {"nav.installed", "설치됨"}, {"nav.favorites", "즐겨찾기"}, {"nav.workshop", "창작마당"},
            {"btn.filters", "필터"}, {"btn.refresh", "새로고침"}, {"btn.settings", "설정"},
            {"btn.apply", "배경화면 적용"}, {"btn.pause", "일시정지"}, {"btn.resume", "재개"},
            {"sec.age_rating", "연령 등급"}, {"sec.properties", "속성"},
            {"sec.custom_props", "사용자 지정 옵션"}, {"pl.title", "재생목록"},
            {"set.tab_perf", "성능 및 GPU"}, {"set.tab_general", "일반"},
            {"set.language", "언어:"}, {"set.auto_tune", "하드웨어 자동 최적화"}
        });
    } else if (code == QLatin1String("zh_CN")) {
        apply({
            {"nav.installed", "已安装"}, {"nav.favorites", "收藏夹"}, {"nav.workshop", "创意工坊"},
            {"btn.filters", "筛选"}, {"btn.refresh", "刷新"}, {"btn.settings", "设置"},
            {"btn.apply", "应用壁纸"}, {"btn.pause", "暂停"}, {"btn.resume", "继续"},
            {"btn.stop_screen", "停止显示器"}, {"btn.reset_filters", "重置筛选"},
            {"sec.sort", "排序"}, {"sec.age_rating", "年龄分级"}, {"sec.type", "类型"},
            {"sec.tags", "标签 / 分类"}, {"sec.properties", "属性"},
            {"sec.custom_props", "自定义选项"}, {"pl.title", "播放列表"},
            {"set.tab_perf", "性能与 GPU"}, {"set.tab_general", "常规"},
            {"set.language", "语言:"}, {"set.auto_tune", "根据硬件自动优化"}
        });
    } else if (code == QLatin1String("zh_TW")) {
        apply({
            {"nav.installed", "已安裝"}, {"nav.favorites", "我的最愛"}, {"nav.workshop", "工作坊"},
            {"btn.filters", "篩選"}, {"btn.refresh", "重新整理"}, {"btn.settings", "設定"},
            {"btn.apply", "套用桌布"}, {"btn.pause", "暫停"}, {"btn.resume", "繼續"},
            {"sec.age_rating", "年齡分級"}, {"sec.properties", "屬性"},
            {"sec.custom_props", "自訂選項"}, {"pl.title", "播放清單"},
            {"set.tab_perf", "效能與 GPU"}, {"set.tab_general", "一般"},
            {"set.language", "語言:"}, {"set.auto_tune", "依硬體自動最佳化"}
        });
    } else if (code == QLatin1String("it")) {
        apply({
            {"nav.installed", "Installati"}, {"nav.favorites", "Preferiti"}, {"nav.workshop", "Workshop"},
            {"btn.filters", "Filtri"}, {"btn.settings", "Impostazioni"}, {"btn.apply", "Applica"},
            {"sec.age_rating", "Classificazione"}, {"sec.properties", "Proprietà"},
            {"pl.title", "Playlist"}, {"set.tab_perf", "Prestazioni & GPU"},
            {"set.tab_general", "Generale"}, {"set.language", "Lingua:"}
        });
    } else if (code == QLatin1String("pl")) {
        apply({
            {"nav.installed", "Zainstalowane"}, {"nav.favorites", "Ulubione"}, {"nav.workshop", "Warsztat"},
            {"btn.filters", "Filtry"}, {"btn.settings", "Ustawienia"}, {"btn.apply", "Zastosuj"},
            {"sec.age_rating", "Kategoria wiekowa"}, {"sec.properties", "Właściwości"},
            {"pl.title", "Playlista"}, {"set.tab_perf", "Wydajność i GPU"},
            {"set.tab_general", "Ogólne"}, {"set.language", "Język:"}
        });
    } else if (code == QLatin1String("uk")) {
        apply({
            {"nav.installed", "Встановлені"}, {"nav.favorites", "Обране"}, {"nav.workshop", "Майстерня"},
            {"btn.filters", "Фільтри"}, {"btn.settings", "Налаштування"}, {"btn.apply", "Застосувати"},
            {"sec.age_rating", "Віковий рейтинг"}, {"sec.properties", "Властивості"},
            {"pl.title", "Плейлист"}, {"set.tab_perf", "Продуктивність і GPU"},
            {"set.tab_general", "Загальні"}, {"set.language", "Мова:"}
        });
    } else if (code == QLatin1String("nl")) {
        apply({
            {"nav.installed", "Geïnstalleerd"}, {"nav.favorites", "Favorieten"}, {"nav.workshop", "Workshop"},
            {"btn.filters", "Filters"}, {"btn.settings", "Instellingen"}, {"btn.apply", "Toepassen"},
            {"sec.age_rating", "Leeftijdsclassificatie"}, {"sec.properties", "Eigenschappen"},
            {"pl.title", "Afspeellijst"}, {"set.tab_perf", "Prestaties & GPU"},
            {"set.tab_general", "Algemeen"}, {"set.language", "Taal:"}
        });
    } else if (code == QLatin1String("ar")) {
        apply({
            {"nav.installed", "المثبتة"}, {"nav.favorites", "المفضلة"}, {"nav.workshop", "الورشة"},
            {"btn.filters", "الفلاتر"}, {"btn.settings", "الإعدادات"}, {"btn.apply", "تطبيق الخلفية"},
            {"sec.age_rating", "التصنيف العمري"}, {"sec.properties", "الخصائص"},
            {"pl.title", "قائمة التشغيل"}, {"set.tab_perf", "الأداء و GPU"},
            {"set.tab_general", "عام"}, {"set.language", "اللغة:"}
        });
    } else if (code == QLatin1String("cs")) {
        apply({
            {"nav.installed", "Nainstalované"}, {"nav.favorites", "Oblíbené"}, {"nav.workshop", "Workshop"},
            {"btn.filters", "Filtry"}, {"btn.settings", "Nastavení"}, {"btn.apply", "Použít"},
            {"sec.age_rating", "Věkové hodnocení"}, {"sec.properties", "Vlastnosti"},
            {"pl.title", "Playlist"}, {"set.tab_perf", "Výkon a GPU"},
            {"set.tab_general", "Obecné"}, {"set.language", "Jazyk:"}
        });
    } else if (code == QLatin1String("sv")) {
        apply({
            {"nav.installed", "Installerade"}, {"nav.favorites", "Favoriter"}, {"nav.workshop", "Workshop"},
            {"btn.filters", "Filter"}, {"btn.settings", "Inställningar"}, {"btn.apply", "Tillämpa"},
            {"sec.age_rating", "Åldersgräns"}, {"sec.properties", "Egenskaper"},
            {"pl.title", "Spellista"}, {"set.tab_perf", "Prestanda & GPU"},
            {"set.tab_general", "Allmänt"}, {"set.language", "Språk:"}
        });
    } else if (code == QLatin1String("vi")) {
        apply({
            {"nav.installed", "Đã cài đặt"}, {"nav.favorites", "Yêu thích"}, {"nav.workshop", "Workshop"},
            {"btn.filters", "Bộ lọc"}, {"btn.settings", "Cài đặt"}, {"btn.apply", "Áp dụng"},
            {"sec.age_rating", "Độ tuổi"}, {"sec.properties", "Thuộc tính"},
            {"pl.title", "Danh sách phát"}, {"set.tab_perf", "Hiệu năng & GPU"},
            {"set.tab_general", "Chung"}, {"set.language", "Ngôn ngữ:"}
        });
    } else if (code == QLatin1String("th")) {
        apply({
            {"nav.installed", "ติดตั้งแล้ว"}, {"nav.favorites", "รายการโปรด"}, {"nav.workshop", "เวิร์กชอป"},
            {"btn.filters", "ตัวกรอง"}, {"btn.settings", "ตั้งค่า"}, {"btn.apply", "ใช้วอลเปเปอร์"},
            {"sec.age_rating", "เรตอายุ"}, {"sec.properties", "คุณสมบัติ"},
            {"pl.title", "เพลย์ลิสต์"}, {"set.tab_perf", "ประสิทธิภาพ & GPU"},
            {"set.tab_general", "ทั่วไป"}, {"set.language", "ภาษา:"}
        });
    }
}

QString I18n::t(const QString &key) const {
    auto it = m_active.find(key);
    if (it != m_active.end()) {
        return it.value();
    }
    auto enIt = m_en.find(key);
    return enIt != m_en.end() ? enIt.value() : key;
}

QString I18n::translateTag(const QString &rawTag) const {
    if (m_resolvedCode != QLatin1String("tr")) {
        return rawTag;
    }
    static const QMap<QString, QString> trTags = {
        {"abstract", "Soyut"},
        {"animal", "Hayvan"},
        {"anime", "Anime"},
        {"cartoon", "Çizgi Film"},
        {"cgi", "CGI"},
        {"cyberpunk", "Cyberpunk"},
        {"fantasy", "Fantastik"},
        {"game", "Oyun"},
        {"girls", "Kızlar"},
        {"guys", "Erkekler"},
        {"interactive", "Etkileşimli"},
        {"landscape", "Manzara"},
        {"medieval", "Orta Çağ"},
        {"memes", "Mizah"},
        {"mmd", "MMD (MikuMikuDance)"},
        {"music", "Müzik"},
        {"nature", "Doğa"},
        {"pixel art", "Piksel Sanatı"},
        {"relaxing", "Rahatlatıcı"},
        {"retro", "Retro"},
        {"sci-fi", "Bilim Kurgu"},
        {"sports", "Spor"},
        {"technology", "Teknoloji"},
        {"television", "Televizyon"},
        {"unspecified", "Belirtilmemiş"},
        {"vehicle", "Araba"}
    };
    const QString key = rawTag.trimmed().toLower();
    auto it = trTags.find(key);
    return it != trTags.end() ? it.value() : rawTag;
}

} // namespace wayloom
