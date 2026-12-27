# LanWave protokol 2 (predlog)

Status: predlog za verziju 2.0, još nije u programu. Nije kompatibilan sa 1.x.

## Šta štiti, a šta ne

| Situacija | Zaštita u 2.0 |
|---|---|
| Neko na istoj mreži prisluškuje | Vidi ko je sa kim povezan i koliko podataka ide, ne i sadržaj |
| Neko šalje poruke u tuđe ime | Nije moguće bez privatnog ključa tog uređaja |
| Neko uzme isti nadimak | Nije sprečeno, ali program upozorava (vidi „Provera osobe”) |
| Neko ko drži server | Vidi kanale i oglasnu tablu, ne i privatne poruke, fajlove i pozive |
| Neko ko ima pristup tvom računaru | Nije zaštićeno: istorija i ključ su nešifrovani na disku |

U P2P režimu glavni kanal je otvoren: vidi ga svako na mreži ko ima LanWave.
Za zatvoren krug ljudi služi server sa pozivnicom.

## Identitet uređaja

- Pri prvom pokretanju program pravi ključ (ECDSA P-256) i samopotpisan sertifikat.
- Čuva ih u `~/.lanwave/identity.pem`, čitljivo samo vlasniku.
- **ID uređaja je SHA-256 otisak javnog ključa** (DER SubjectPublicKeyInfo), zapisan kao 64 mala hex znaka.
  Zato se ID ne može prisvojiti, a promena ključa uvek znači nov ID.
- Računar i telefon iste osobe su dva uređaja, sa dva ID-ja.
- Kad se fajl izgubi, uređaj postaje nov. Ključ se ne kopira na drugi uređaj.

## Veza

- TLS 1.3, obe strane šalju sertifikat. Bez sertifikata veza se odbija.
- Lanac sertifikata, ime i datumi se ne proveravaju, jer na lokalnoj mreži nema ko da ih potvrdi, a satovi
  često nisu tačni. Umesto toga se proverava ID izračunat iz ključa.
- Ko otvara vezu zna koji ID očekuje. Ako se ne poklopi, prekida pre slanja ijedne poruke.
- Verzija protokola je u ALPN-u: `lanwave/2` za poruke, `lanwave-file/2` za fajlove.
- Unutar TLS-a svaka poruka je jedan JSON objekat u jednom redu (UTF-8, `\n`), najviše 8 MiB.
- Nepoznati tipovi poruka i nepoznata polja se preskaču, da bi 2.x mogao da se širi.

## Portovi

| Port | Upotreba |
|---|---|
| UDP 53000 | pronalaženje uređaja |
| TCP 53001 | P2P poruke i fajlovi |
| TCP 53010 | server: poruke |
| TCP 53011 | server: tunel između dva klijenta |

Port 53002 više nije potreban.

## Pronalaženje na mreži (P2P)

Uređaj svakih 5 s šalje broadcast:

```json
{"lanwave":2,"id":"<ID>","port":53001}
```

To je samo nagoveštaj gde se uređaj nalazi. Nadimak, status i odjava idu tek kroz TLS vezu, pa niko ne može
lažnim UDP paketom da promeni ime ili „ugasi” drugog korisnika. IP adresa može da se unese i ručno.

- Između dva uređaja postoji jedna stalna veza. Prisutnost je stanje te veze.
- Ako obe strane istovremeno otvore vezu, ostaje ona koju je otvorio uređaj sa manjim ID-jem.
- Svaka strana šalje `heartbeat` na 10 s. Posle 30 s tišine veza se prekida.

## Poruke

Prva poruka u oba smera je `hello`:

```json
{"type":"hello","nickname":"Ana","status":"online","device":"desktop","caps":["voice","files"]}
```

`device` je `desktop` ili `phone`. Podaci o računaru (sistem, procesor, memorija, korisničko ime) se ne šalju
dok ih korisnik sam ne uključi. Avatar ide posebnom porukom.

| Tip | Polja |
|---|---|
| `chat` | `message_id`, `channel`, `text` |
| `private` | `message_id`, `text` |
| `edit`, `delete` | `message_id`, `channel`*, `text` (samo `edit`) |
| `reaction`, `pin` | `message_id`, `channel`*, `emoji` ili `pinned` |
| `receipt` | `message_id`, `channel`*, `read` |
| `status`, `avatar`, `typing`, `buzz` | po jedno polje ili nijedno |
| `file_offer`, `file_accept`, `file_reject` | `transfer_id`, uz ponudu `filename`, `size`, `sha256`, `kind` |
| `board_post`, `board_sync` | objave |
| `ping`, `pong`, `heartbeat`, `bye`, `error` | održavanje veze |
| `call_*` | rezervisano za pozive (3.0) |

\* Bez polja `channel` poruka pripada privatnom razgovoru.

- Pošiljalac je uvek vlasnik veze. Polje `id` u poruci se ne koristi za identitet u P2P režimu.
- Poruka se ponavlja do potvrde, najviše pet puta. Primalac po `message_id` odbacuje duplikate.
- Izmenu i brisanje prihvata samo od autora poruke.

## Fajlovi

Primalac prihvata ponudu, a pošiljalac otvara posebnu vezu `lanwave-file/2` ka istom uređaju. Šalje jedan
red sa `transfer_id` i zatim tačno `size` bajtova. Primalac proverava ID pošiljaoca, veličinu i `sha256`
pre nego što fajl dobije pravo ime.

## Server

- Server ima svoj ključ i ID, na isti način kao uređaj.
- Ulaz je preko pozivnice: `lanwave://192.168.1.10:53010#<ID servera>.<tajna>`. Klijent iz nje zna koji ključ
  da očekuje, pa ni prvo povezivanje ne može da se presretne.
- Klijent šalje tajnu u prvom `hello`. Server čuva samo njen heš i pamti ID uređaja, pa pozivnica više nije
  potrebna. Administrator može da poništi pozivnicu ili ukloni uređaj.
- Server svakoj prosleđenoj poruci sam upisuje `from` na osnovu ključa pošiljaoca.
- **Privatne poruke, fajlovi i dogovor o pozivu idu kroz tunel.** Server obema stranama daje jednokratan broj,
  one ga pošalju na port 53011 i zatim kroz tu vezu otvore svoj TLS. Proveravaju ID jedna drugoj direktno, a
  server prenosi samo šifrovane bajtove.
- Kanale i oglasnu tablu server čita, jer ih on deli članovima.

Spisak članova daje server. Zlonameran server bi mogao da prikaže tuđ nadimak uz svoj ID; to otkriva provera
osobe.

## Provera osobe

ID dokazuje da je to isti uređaj kao ranije, ali ne i čiji je. Zato:

- Uz korisnika piše „provereno” ili „nije provereno”.
- Dve osobe porede kod od 60 cifara, uživo ili telefonom. Kod se računa iz oba ID-ja, poređana po abecedi:
  SHA-256 nad `lanwave-verify-2`, ID A, ID B; uzima se broj po modulu 10^60. Kasnije i QR kod na telefonu.
- Kad se pojavi nov ID sa nadimkom već poznatog korisnika, program to jasno kaže. Tako izgleda i nov
  telefon i pokušaj lažnog predstavljanja, pa treba ponovo uporediti kod.

## Prelazak sa 1.x

Stari razgovori ostaju u istoriji i pretrazi. Pošto stari ID ničim nije dokazan, program ga ne povezuje sam sa
novim; korisnik može ručno da spoji dva razgovora.

## Pozivi (3.0)

Dogovor o pozivu ide istom vezom ili tunelom između dva proverena ID-ja, uključujući otisak WebRTC ključa.
Zvuk i slika idu direktno između uređaja, bez spoljnih servera.
