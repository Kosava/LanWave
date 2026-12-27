# LanWave (C++ / Qt6)

LAN/mrežni chat za lokalnu mrežu — port Python/PyQt6 verzije na **C++17 + Qt 6 Widgets**.

> Ranije ime projekta je bilo „BorgChat NG”. Pri prvom pokretanju se stara podešavanja
> i `~/.borgchat_ng/` automatski prenose u `~/.lanwave/`.

- P2P otkrivanje korisnika u mreži (UDP broadcast) **ili** dedicated server
- kanali, privatni razgovori, `/komande`, reakcije, odgovori, zakačene poruke, izmena/brisanje, „kuca…” indikator
- slanje fajlova/foldera (folder se pakuje u ZIP), slika i glasovnih poruka
- 11 tema, 19 jezika, oglasna tabla, globalna pretraga (Ctrl+Shift+F), izvoz TXT/HTML
- globalna prečica za prikaz/sakrivanje prozora (Windows + X11)
- **C++ plugini** (`QPluginLoader`)

**Protokol je 100% isti kao u Python verziji** — C++ i Python klijenti/serveri se međusobno
vide i razgovaraju (proveravano u server modu, v. `tests/interop/`). Podešavanja (`QSettings`,
`LanWave / LanWave`) i istorija (`~/.lanwave/`) su isti kao u Python verziji LanWave.

## Zavisnosti

| | Arch Linux | Windows |
|---|---|---|
| Qt ≥ 6.4 (Core, Gui, Widgets, Network, Multimedia) | `qt6-base qt6-svg qt6-multimedia` (+ `qt6-multimedia-ffmpeg`) | Qt 6.x za MinGW ili MSVC (Qt installer) |
| Alati | `cmake ninja` | CMake, Ninja, [NSIS](https://nsis.sourceforge.io/) (`winget install NSIS.NSIS`) |
| Prečica (X11) | `libx11` | — (ugrađeno `RegisterHotKey`) |

## Arch Linux — paket

```bash
cd packaging/arch
makepkg -si        # izgradi i instaliraj
makepkg            # samo napravi lanwave-1.2.0-1-x86_64.pkg.tar.zst
```

Instalira `/usr/bin/lanwave`, `/usr/bin/lanwave-server`, `.desktop` + ikonu, plugine u
`/usr/lib/lanwave/plugins/` i SDK zaglavlje `IPlugin.h`.

## Windows — NSIS instaler (.exe)

U „x64 Native Tools” / Qt konzoli (PowerShell):

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
      -DCMAKE_PREFIX_PATH=C:\Qt\6.8.0\mingw_64 -DLANWAVE_BUILD_TESTS=OFF
cmake --build build
cd build
cpack -G NSIS            # -> LanWave-1.2.0-win64.exe
```

`cpack` sam poziva **windeployqt** (kopira Qt DLL-ove i plugine), pravi prečice u Start meniju i na
desktopu, dodaje Windows Firewall pravilo (samo privatne mreže) i deinstalator.
Ako windeployqt nije pronađen, CMake upozori — dodaj `<Qt>\bin` u `PATH`.

## Ručni build (razvoj)

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/lanwave                 # klijent
./build/lanwave-server 53010    # samostalni server (chat + relej fajlova 53011)
```

Opcije: `-DLANWAVE_BUILD_TESTS=OFF`, `-DLANWAVE_BUILD_PLUGINS=OFF`, `-DLANWAVE_ENABLE_X11_HOTKEY=OFF`.

## Novo u verziji 1.2

- ✓ označava prijem poruke, a ✓✓ prikaz u aktivnom razgovoru. Na kanalima
  brojevi označavaju koliko je korisnika potvrdilo prijem i prikaz. Kod glasovnih
  poruka prikaz ne znači da je snimak preslušan. Slanje potvrda čitanja možeš
  isključiti u podešavanjima razgovora. Potvrde se prikazuju dok je razgovor otvoren.
  Stariji klijenti mogu da primaju poruke bez slanja potvrda.
- **Prikaz → Galerija razgovora** (Ctrl+G) ili klik na sliku otvara galeriju.
  Strelice menjaju sliku, + i − zumiraju, 0 uklapa sliku u prozor, F11 menja
  režim celog ekrana, a Ctrl+S čuva kopiju.
- Desni klik na korisnika → **Dodaj u omiljene**. Zvezdicom označeni korisnici
  pojavljuju se ispod tvog profila. Lista se čuva lokalno.

## Slanje poruka i priloga u verziji 1.1

Tekst koji još nije predat TCP vezi čeka u memoriji do ponovnog povezivanja.
Brojač u statusnoj traci prikazuje broj preostalih slanja po primaocu.
Red prima do 4096 slanja i ukupno 32 MiB. Pri izlasku se ne čuva.
Protokol nema potvrdu prijema. Prekid nakon predaje TCP vezi može dovesti do gubitka poruke.
P2P kanali šalju samo korisnicima koji su bili dostupni pri slanju.

Prevuci fajlove, foldere ili slike na razgovor ili nalepi sliku pomoću Ctrl+V.
Pre potvrde proveri primaoce. Na kanalu se slike nude svim dostupnim korisnicima,
dok za obične fajlove i foldere biraš jednog primaoca. Slike iz klipborda uz uključenu
istoriju ostaju u `~/.lanwave/sent_images/`, a bez istorije u privremenom folderu do izlaska.

## Testovi

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

`test_core`, `test_network` (P2P + server + prenos fajlova), `test_hotkey`, `test_ui`, `test_plugins`.
Na Linuxu sa Python 3 CTest uključuje i `test_single_instance`. Interop sa Python verzijom: `tests/interop/`
(`LANWAVE_PY_DIR` pokazuje na Python projekat).

## Plugini

Plugin je deljena biblioteka sa jednom klasom:

```cpp
#include "IPlugin.h"

class HelloPlugin : public QObject, public bc::IPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID LANWAVE_PLUGIN_IID)
    Q_INTERFACES(bc::IPlugin)
public:
    QString name() const override { return "Hello"; }
    void onMessageReceived(const QString &channel, const QString &sender, const QString &text) override {
        if (text == "!hello" && app()) app()->sendChatMessage(channel, "Zdravo!");
    }
};
```

Hook-ovi: `onLoad/onUnload`, `onMessageReceived`, `onPrivateMessage`, `onUserJoined`, `onUserLeft`, `onFileOffer`.
`app()` nudi `sendChatMessage`, `sendPrivateMessage`, `showNotification`, `currentStatus`, `displayNameFor`.
Gotov `.so`/`.dll` ide u `plugins/` pored programa, `/usr/lib/lanwave/plugins/` ili `~/.lanwave/plugins/`.
Primeri: `plugins/` (message_logger, currency_converter, autoresponder). Meni **Plugini → Ponovo učitaj**.

## Poznata ograničenja

- Globalna prečica ne radi na Wayland-u (nema standardnog API-ja) — u Podešavanjima se vidi razlog.
- ZIP za slanje foldera je bez kompresije i do 4 GiB.
- Windows i Arch paketi su pisani i proveravani (CMake/PKGBUILD logika, simulirani `package()`),
  ali ovde nisu pravo izgrađeni na tim sistemima.
- Prijem fajlova: prihvataju se samo transferi koje je korisnik odobrio (ili auto-prihvaćene slike/glasovne
  poruke), postojeći fajlovi se nikad ne prepisuju (`ime (1).ext`), a imena se čiste od znakova nevažećih na Windowsu.
- Licenca projekta nije određena — dodaj `LICENSE` i podesi `license=` u `packaging/arch/PKGBUILD`.
