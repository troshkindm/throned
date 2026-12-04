<!-- throned:lang=en -->
## What's new

A bug-fix release on top of 1.6.0, with a reworked simple routing editor and another catch-up with Throne.

### From Throned

- The simple routing editor has one field to find or add rules: type a site, a program or an IP address, or paste a whole list, and it shows what already matches and what will be added. Programs found on this computer, Microsoft Store apps included, are offered in a block of their own.
- Quick lists in the simple editor are edited as plain text, one rule per line.
- The routing editor takes its corner rounding from the theme and no longer draws outlines inside outlines.

Fixed:

- Deleting the current group no longer crashes the application.
- Clicking the Speed column sorts comfortable rows by speed. Profiles without a test result stay at the bottom in either direction, for ping as well, and the column fits readings such as 120.00Mbps.
- Favourites: profiles are added and removed reliably, the tab opens next to a subscription group, the view is translated, and a subscription's notice no longer shows above it.
- With "Use proxy" off, subscriptions are fetched directly even while the system proxy is on. The kill switch still sends them through the proxy.
- A long provider notice in the subscription card scrolls.
- The Routing settings buttons stay above the taskbar, and maximized settings windows no longer cover it.
- The runtime overview stays inside its panel.

### From Throne

These arrived by merging the upstream project.

- Profiles can be imported into and moved between subscription groups, and a refresh keeps the provider's order.
- SOCKS profiles have a network gateway option. Importing a single Xray config keeps its dialerProxy chains, and custom Xray configs can be routing rule outbounds; auto selectors no longer can.
- WARP endpoints show their Cloudflare node and can be filtered by it. The WARP finder retries at a slower pace when the fast pass confirms nothing.
- The exit IP menu has a service check, JSON rule-sets are accepted, and compact rows let you reorder the profile columns.
- Profile tests default to five seconds, close their Xray connections when they end, and show Unknown instead of a dialog when the network is down.
- Logs colour levels, connection ids, domains and addresses, and the connections table shows each program's icon.
- The window title shows the version and administrator state. After a group is deleted, the one before it is selected.
- The interface language follows the system language rather than the exact locale, and input methods work in the route picker's profile search.
- "Proxy without exit" is now "Bypass WARP". Yandex DoH is among the direct DNS presets.
- sing-box updated, with kill switch and network setup fixes on macOS.
<!-- throned:lang=end -->

<details>
<summary>Русский</summary>

<!-- throned:lang=ru -->
## Что нового

Исправительный выпуск поверх 1.6.0: переделанный простой редактор маршрутизации и очередное слияние с Throne.

### От Throned

- В простом редакторе маршрутизации одно поле, чтобы найти или добавить правило: введите сайт, программу или IP-адрес либо вставьте целый список, и оно покажет, что уже есть и что будет добавлено. Программы, найденные на компьютере, включая приложения из Microsoft Store, вынесены в отдельный блок.
- Быстрые списки в простом редакторе правятся обычным текстом, по правилу на строку.
- Скругления в редакторе маршрутизации берутся из темы, рамок внутри рамок больше нет.

Исправлено:

- Удаление текущей группы больше не роняет приложение.
- Щелчок по столбцу «Скорость» сортирует просторные строки по скорости. Профили без результата теста остаются внизу в обе стороны, для пинга тоже, а столбец вмещает значения вроде 120.00Mbps.
- Избранное: профили надёжно добавляются и убираются, вкладка открывается рядом с группой-подпиской, всё переведено, а объявление подписки больше не висит над избранным.
- При выключенном «Использовать прокси» подписки скачиваются напрямую, даже когда включён системный прокси. С kill switch они по-прежнему идут через прокси.
- Длинное объявление провайдера в карточке подписки прокручивается.
- Кнопки окна настроек маршрутизации не уходят под панель задач, а развёрнутые окна настроек больше её не перекрывают.
- Обзор на вкладке «Статистика» не вылезает за свою панель.

### Из Throne

Это пришло при слиянии с исходным проектом.

- Профили можно импортировать в группы-подписки и переносить между ними, а обновление сохраняет порядок провайдера.
- У профилей SOCKS появился параметр сетевого шлюза. Импорт одиночного конфига Xray сохраняет цепочки dialerProxy, а свои конфиги Xray можно ставить выходом правил маршрутизации; автовыбор больше нельзя.
- У адресов WARP видна нода Cloudflare, по ней можно фильтровать. Поиск WARP повторяет проверку медленнее, если быстрый проход ничего не подтвердил.
- В меню внешнего IP есть проверка сервисов, принимаются наборы правил в JSON, а в компактных строках можно менять порядок столбцов.
- Тест профиля по умолчанию длится пять секунд, закрывает свои соединения Xray по окончании и показывает «Неизвестно» вместо диалога, когда нет сети.
- В логах выделены уровни, номера соединений, домены и адреса, а в таблице подключений у каждой программы есть значок.
- В заголовке окна видны версия и права администратора. После удаления группы выбирается предыдущая.
- Язык интерфейса подбирается по языку системы, а не по точной локали, а в поиске профиля в выборе маршрута работают методы ввода.
- «Прокси без выхода» теперь называется «В обход WARP». Yandex DoH добавлен в пресеты прямого DNS.
- Обновлён sing-box, исправлены kill switch и настройка сети на macOS.
<!-- throned:lang=end -->

</details>
