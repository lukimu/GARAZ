// ====================================================================================================
//                                KOD DLA ARDUINO (SLAVE - TERMINAL)
// ====================================================================================================
// Zadanie: Odczyt z klawiatury 4x4, czytnika RFID, obsługa ekranu LCD 16x2 i transmisja przez MAX485.
// Ekran LCD jest wygaszany po bezczynności lub po zakończeniu akcji. Procesor Arduino pracuje cały czas.
// ====================================================================================================

// Dołączenie biblioteki do sprzętowej obsługi magistrali SPI (wymaganej przez moduł RFID RC522)
#include <SPI.h>

// Dołączenie biblioteki do obsługi czytnika RFID MFRC522 (obsługa kart i breloków Mifare 13.56 MHz)
#include <MFRC522.h>

// Dołączenie biblioteki do sprzętowej obsługi magistrali I2C (piny A4 - SDA, A5 - SCL na Arduino)
#include <Wire.h>

// Dołączenie biblioteki do obsługi wyświetlacza LCD 16x2 za pośrednictwem konwertera I2C (układ PCF8574)
#include <LiquidCrystal_I2C.h>

// Dołączenie biblioteki do matrycowej obsługi klawiatury 4x4 metodą multipleksowania
#include <Keypad.h>

// Dołączenie biblioteki do emulacji programowego portu szeregowego UART na dowolnych pinach I/O
#include <SoftwareSerial.h>


// ----------------------------------------------------------------------------------------------------
// SEKCJA 1: KONFIGURACJA PINÓW DLA CZYTNIKA RFID-RC522 (MAGISTRALA SPI)
// ----------------------------------------------------------------------------------------------------
// Definicja pinu resetującego moduł RFID (podłączony do pinu cyfrowego D9 Arduino)
#define RST_PIN   9  

// Definicja pinu wyboru układu Slave Select / SDA (podłączony do pinu cyfrowego D10 Arduino)
#define SS_PIN    10 

// Tworzenie instancji obiektu rfid o nazwie 'rfid', przekazując piny SS oraz RST
MFRC522 rfid(SS_PIN, RST_PIN);


// ----------------------------------------------------------------------------------------------------
// SEKCJA 2: KONFIGURACJA WYŚWIETLACZA LCD 16x2 (MAGISTRALA I2C)
// ----------------------------------------------------------------------------------------------------
// Tworzenie instancji obiektu lcd:
// 0x27 -> domyślny adres magistrali I2C (w niektórych modułach może to być 0x3F)
// 16   -> liczba kolumn znaków na ekranie
// 2    -> liczba wierszy tekstu
LiquidCrystal_I2C lcd(0x27, 16, 2);


// ----------------------------------------------------------------------------------------------------
// SEKCJA 3: KONFIGURACJA KLAWIATURY MATRYCOWEJ 4x4
// ----------------------------------------------------------------------------------------------------
// Deklaracja liczby wierszy w klawiaturze matrycowej
const byte ROWS = 4;

// Deklaracja liczby kolumn w klawiaturze matrycowej
const byte COLS = 4;

// Definicja fizycznej mapy klawiszy odwzorowującej ułożenie przycisków na klawiaturze 4x4
char keys[ROWS][COLS] = {
  {'1','2','3','A'}, // Wiersz 0: klawisze 1, 2, 3 oraz litera A
  {'4','5','6','B'}, // Wiersz 1: klawisze 4, 5, 6 oraz litera B
  {'7','8','9','C'}, // Wiersz 2: klawisze 7, 8, 9 oraz litera C
  {'*','0','#','D'}  // Wiersz 3: gwiazdka (*), zero (0), krzyżyk (#) oraz litera D
};

// Przypisanie pinów Arduino do kolejnych wierszy klawiatury (D2, D3, D4, D5)
byte rowPins[ROWS] = {2, 3, 4, 5};    

// Przypisanie pinów Arduino do kolejnych kolumn klawiatury (D6, D7, D8 oraz A0 działający jako pin cyfrowy)
byte colPins[COLS] = {6, 7, 8, A0};   

// Utworzenie instancji obiektu klawiatury za pomocą funkcji pomocniczej makeKeymap
Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);


// ----------------------------------------------------------------------------------------------------
// SEKCJA 4: KONFIGURACJA MODUŁU MAX485 (SOFTWARE SERIAL)
// ----------------------------------------------------------------------------------------------------
// Definicja pinu odbiorczego RX dla SoftwareSerial (połączony z pinem RO modułu MAX485)
#define RS485_RX    A2 

// Definicja pinu nadawczego TX dla SoftwareSerial (połączony z pinem DI modułu MAX485)
#define RS485_TX    A1 

// Definicja pinu kierunku transmisji (połączony z zmostkowanymi wejściami DE oraz /RE modułu MAX485)
#define RS485_DE_RE A3 

// Utworzenie programowego portu szeregowego na pinach A2 (RX) oraz A1 (TX)
SoftwareSerial rs485(RS485_RX, RS485_TX);


// ----------------------------------------------------------------------------------------------------
// SEKCJA 5: ZMIENNE ZARZĄDZANIA WYŚWIETLACZEM I CZASEM (TIMERY)
// ----------------------------------------------------------------------------------------------------
// Zmienna flagowa przechowująca informację, czy podświetlenie LCD jest włączone (true) czy wygaszone (false)
bool isLcdOn = false;

// Zmienna przechowująca czas (w ms od startu mikrokontrolera), w którym nastąpiła ostatnia aktywność
unsigned long lastActivityTime = 0;

// Stała określająca czas braku reakcji w milisekundach (15000 ms = 15 sekund), po którym ekran gaśnie
const unsigned long LCD_TIMEOUT = 15000;


// ----------------------------------------------------------------------------------------------------
// FUNKCJA: wakeUpLCD() - Włącza podświetlenie i wyświetlanie na ekranie LCD
// ----------------------------------------------------------------------------------------------------
void wakeUpLCD() {
  // Sprawdzenie, czy wyświetlacz jest aktualnie wygaszony
  if (!isLcdOn) {
    // Włączenie wewnętrznego kontrolera generowania obrazu LCD
    lcd.display();    
    // Włączenie tranzystora sterującego diodami podświetlenia matrycy
    lcd.backlight();  
    // Przestawienie flagi stanu na włączony
    isLcdOn = true;
    // Wypisanie komunikatu diagnostycznego na sprzętowy port USB (Monitor Szeregowy)
    Serial.println(F("[LCD] Ekran zostal WLACZONY (wykryto aktywnosc)."));
  }
  // Zaktualizowanie znacznika czasu ostatniej aktywności na aktualną wartość licznika millis()
  lastActivityTime = millis(); 
}


// ----------------------------------------------------------------------------------------------------
// FUNKCJA: turnOffLCD() - Całkowicie gasi podświetlenie i wyłącza matrycę LCD
// ----------------------------------------------------------------------------------------------------
void turnOffLCD() {
  // Sprawdzenie, czy ekran jest obecnie włączony
  if (isLcdOn) {
    // Wyczyszczenie pamięci bufora znaków ekranu
    lcd.clear();
    // Odcięcie zasilania podświetlenia LED modułu I2C
    lcd.noBacklight(); 
    // Wyłączenie generowania znaków na matrycy ciekłokrystalicznej (redukcja poboru prądu)
    lcd.noDisplay();   
    // Przestawienie flagi stanu na wygaszony
    isLcdOn = false;
    // Wypisanie informacji diagnostycznej do komputera przez USB
    Serial.println(F("[LCD] Ekran zostal WYLACZONY (spoczynek)."));
  }
}


// ----------------------------------------------------------------------------------------------------
// FUNKCJA: sendRS485(String data) - Wysyła ramkę tekstową przez magistralę RS485 do ESP32
// ----------------------------------------------------------------------------------------------------
void sendRS485(String data) {
  // Wypisanie wysyłanej komendy do Monitora Szeregowego w celach testowych
  Serial.print(F("[RS485 TX -> ESP32]: "));
  Serial.println(data);

  // Ustawienie stanu WYSOKIEGO na pinach DE/RE - przełącza moduł MAX485 w tryb NADAWANIA
  digitalWrite(RS485_DE_RE, HIGH);
  // Odczekanie 5 ms na stabilizację napięć i linii różnicowych magistrali RS485
  delay(5);

  // Wysłanie danych wirtualnym portem szeregowym z dołączeniem znaku nowej linii '\n'
  rs485.println(data);

  // Blokujące oczekiwanie, aż ostatni bit danych z bufora UART fizycznie opuści rejestr nadawczy
  rs485.flush();

  // Ustawienie stanu NISKIEGO na pinach DE/RE - natychmiastowy powrót w tryb ODBIORU danych
  digitalWrite(RS485_DE_RE, LOW);
}


// ----------------------------------------------------------------------------------------------------
// FUNKCJA: parseAndDisplayLCD(String msg) - Dekoduje ramkę z ESP32 i wyświetla tekst na LCD
// Format ramki: "LCD:TekstWiersz1|TekstWiersz2"
// ----------------------------------------------------------------------------------------------------
void parseAndDisplayLCD(String msg) {
  // Wypisanie odebranej ramki do Monitora Szeregowego
  Serial.print(F("[RS485 RX <- ESP32]: "));
  Serial.println(msg);

  // Wybudzenie ekranu LCD (jeśli był wygaszony), aby użytkownik mógł przeczytać komunikat
  wakeUpLCD();

  // Usunięcie pierwszych 4 znaków ("LCD:") z otrzymanego ciągu znaków
  msg.remove(0, 4); 
  
  // Wyszukanie indeksu separatora pionowej kreski '|' rozdzielającego wiersz 1 od wiersza 2
  int separatorIndex = msg.indexOf('|');
  // Deklaracja zmiennej na tekst pierwszej linii
  String line1 = "";
  // Deklaracja zmiennej na tekst drugiej linii
  String line2 = "";

  // Sprawdzenie, czy w odebranym ciągu znaleziono znak separatora '|'
  if (separatorIndex != -1) {
    // Pobranie fragmentu tekstu od indeksu 0 do separatora (tekst dla wiersza 0)
    line1 = msg.substring(0, separatorIndex);
    // Pobranie fragmentu tekstu od znaku za separatorem do końca ciągu (tekst dla wiersza 1)
    line2 = msg.substring(separatorIndex + 1);
  } else {
    // Jeśli z jakiegoś powodu brak separatora, cały tekst trafi do pierwszej linii
    line1 = msg;
  }

  // Wyczyszczenie dotychczasowej zawartości wyświetlacza LCD
  lcd.clear();
  // Ustawienie kursora w kolumnie 0, wierszu 0 (górna linia)
  lcd.setCursor(0, 0);
  // Wyświetlenie tekstu pierwszej linii
  lcd.print(line1);
  // Ustawienie kursora w kolumnie 0, wierszu 1 (dolna linia)
  lcd.setCursor(0, 1);
  // Wyświetlenie tekstu drugiej linii
  lcd.print(line2);

  // Zaktualizowanie czasu ostatniej aktywności
  lastActivityTime = millis();

  // Sprawdzenie, czy odebrany komunikat oznacza koniec danej procedury dostępu
  if (line1.indexOf("OTWARTO") >= 0 || 
      line1.indexOf("ZLY KOD") >= 0 || 
      line1.indexOf("BLAD") >= 0 || 
      line1.indexOf("CZAS") >= 0 ||
      line1.indexOf("ZAMKNIETA") >= 0) {
        
    // Wypisanie informacji, że operacja dobiegła końca
    Serial.println(F("[LCD] Odebrano komunikat koncowy. Ekran zgasnie za 3 sekundy..."));
    // Odczekanie 3000 ms (3 sekundy), aby użytkownik zdążył zapoznać się z treścią na ekranie
    delay(3000);   
    // Zgaszenie wyłącznie ekranu LCD (procesor Arduino działa dalej)
    turnOffLCD();  
  }
}


// ----------------------------------------------------------------------------------------------------
// GŁÓWNA FUNKCJA INICJALIZACYJNA: setup() - Wykonywana jednorazowo po włączeniu zasilania
// ----------------------------------------------------------------------------------------------------
void setup() {
  // Inicjalizacja sprzętowego portu szeregowego USB do komunikacji z komputerem z prędkością 9600 bodów
  Serial.begin(9600);
  // Wyświetlenie nagłówka startowego w Monitorze Szeregowym
  Serial.println(F("========================================"));
  Serial.println(F("   START TERMINALA ARDUINO (SLAVE)      "));
  Serial.println(F("========================================"));

  // Inicjalizacja kontrolera wyświetlacza LCD przez magistralę I2C
  lcd.init();

  // Inicjalizacja sprzętowej magistrali SPI dla czytnika RFID
  SPI.begin();
  // Inicjalizacja i konfiguracja rejestrów modułu RFID RC522
  rfid.PCD_Init();

  // Konfiguracja pinu DE/RE jako wyjście cyfrowe
  pinMode(RS485_DE_RE, OUTPUT);
  // Ustawienie stanu LOW na pinie DE/RE - domyślnie pracujemy w trybie NASŁUCHU (ODBIÓR)
  digitalWrite(RS485_DE_RE, LOW); 
  // Rozpoczęcie pracy programowego portu szeregowego RS485 z prędkością 9600 bodów
  rs485.begin(9600);

  // Wygaszenie ekranu LCD na start systemu (urządzenie czeka w spoczynku)
  turnOffLCD();
  // Informacja o gotowości do pracy
  Serial.println(F("[ARDUINO] System gotowy. Czekam na klawisz lub karte RFID..."));
}


// ----------------------------------------------------------------------------------------------------
// GŁÓWNA PĘTLA PROGRAMU: loop() - Wykonywana w nieskończoność
// ----------------------------------------------------------------------------------------------------
void loop() {
  // ------------------------------------------------------------------
  // KROK 1: SPRAWDZENIE, CZY NADESZŁY DANE Z MAGISTRALI RS485 OD ESP32
  // ------------------------------------------------------------------
  // Sprawdzenie, czy w buforze odbiorczym SoftwareSerial znajdują się jakiekolwiek bajty
  if (rs485.available()) {
    // Odczytanie całego ciągu znaków aż do napotkania ogranicznika nowej linii '\n'
    String incoming = rs485.readStringUntil('\n');
    // Usunięcie białych znaków (np. spacji, \r) z początku i końca ciągu
    incoming.trim();
    // Sprawdzenie, czy odebrana ramka zaczyna się od wymaganego prefiksu "LCD:"
    if (incoming.startsWith("LCD:")) {
      // Przekazanie ramki do funkcji odpowiedzialnej za rozłożenie tekstu i wyświetlenie go na LCD
      parseAndDisplayLCD(incoming);
    }
  }

  // ------------------------------------------------------------------
  // KROK 2: SKANOWANIE STANU KLAWIATURY MATRYCOWEJ 4x4
  // ------------------------------------------------------------------
  // Odpytanie biblioteki Keypad, czy wciśnięto fizyczny przycisk na klawiaturze
  char key = keypad.getKey();
  // Jeśli zwrócony znak jest różny od zera (czyli naciśnięto klawisz)
  if (key) {
    // Podświetlenie ekranu LCD po wykryciu dotknięcia klawisza
    wakeUpLCD(); 

    // Wypisanie naciśniętego klawisza do Monitora Szeregowego USB
    Serial.print(F("[KLAWIATURA] Wcisnieto: "));
    Serial.println(key);

    // Wysłanie ramki z naciśniętym klawiszem do ESP32 (np. "KEY:1")
    sendRS485("KEY:" + String(key)); 
  }

  // ------------------------------------------------------------------
  // KROK 3: SKANOWANIE POLA CZYTNIKA RFID RC522
  // ------------------------------------------------------------------
  // Sprawdzenie dwóch warunków: czy w polu anteny pojawiła się karta ORAZ czy udało się odczytać jej nagłówek
  if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
    // Podświetlenie ekranu LCD po zbliżeniu karty
    wakeUpLCD(); 

    // Deklaracja zmiennej tekstowej na sformatowany numer UID karty
    String uidStr = "";
    // Pętla iterująca po wszystkich bajtach numeru UID (zazwyczaj 4 bajty)
    for (byte i = 0; i < rfid.uid.size; i++) {
      // Jeśli wartość bajtu jest mniejsza niż 0x10 (16 dziesiętnie), dodajemy wiodące zero (np. "0A" zamiast "A")
      if (rfid.uid.uidByte[i] < 0x10) uidStr += "0";
      // Konwersja bajtu na zapis w systemie szesnastkowym (HEX) i dopisanie do ciągu
      uidStr += String(rfid.uid.uidByte[i], HEX);
    }
    // Zamiana wszystkich małych liter w numerze UID na wielkie litery
    uidStr.toUpperCase();

    // Wypisanie odczytanego identyfikatora UID w Monitorze Szeregowym USB
    Serial.print(F("[RFID] Odczytano UID: "));
    Serial.println(uidStr);

    // Wysłanie ramki z numerem karty do ESP32 (np. "RFID:A1B2C3D4")
    sendRS485("RFID:" + uidStr); 

    // Wysłanie komendy zatrzymania transmisji do karty (zapobiega ciągłemu odczytywaniu tej samej karty)
    rfid.PICC_HaltA();
    // Zatrzymanie szyfrowania na czytniku RC522
    rfid.PCD_StopCrypto1();
    // Krótka pauza 300 ms dla eliminacji drgań i wielokrotnego odczytu
    delay(300);
  }

  // ------------------------------------------------------------------
  // KROK 4: KONTROLA CZASU BEZCZYNNOŚCI (SAMOCZYNNE GASZENIE EKRANU LCD)
  // ------------------------------------------------------------------
  // Sprawdzenie, czy ekran jest włączony ORAZ czy od ostatniej aktywności minęło więcej niż 15 sekund
  if (isLcdOn && (millis() - lastActivityTime > LCD_TIMEOUT)) {
    // Wypisanie informacji o wygaszeniu ekranu z powodu braku aktywności
    Serial.println(F("[LCD] Timeout 15s bezczynnosci. Gaszenie ekranu."));
    // Wywołanie funkcji gaszącej ekran LCD
    turnOffLCD();
  }
}
