// ====================================================================================================
//                                 KOD DLA ESP32 (MASTER - CENTRALA)
// ====================================================================================================
// Zadanie: Weryfikacja kart RFID, buforowanie i sprawdzanie PIN-u, sterowanie przekaźnikiem bramy,
// obsługa łączności Wi-Fi, wysyłanie komunikatów MQTT oraz sterowanie komunikatami LCD na Arduino.
// ====================================================================================================

// Dołączenie biblioteki do obsługi stosu sieciowego Wi-Fi układu ESP32
#include <WiFi.h>

// Dołączenie biblioteki PubSubClient do obsługi protokołu MQTT
#include <PubSubClient.h>


// ----------------------------------------------------------------------------------------------------
// SEKCJA 1: KONFIGURACJA PARAMETRÓW SIECI WI-FI ORAZ BROKERA MQTT
// ----------------------------------------------------------------------------------------------------
// Nazwa domowej sieci bezprzewodowej Wi-Fi (SSID)
const char* ssid        = "TWOJA_NAZWA_WIFI";

// Hasło dostępowe do sieci Wi-Fi
const char* password    = "TWOJE_HASLO_WIFI";

// Adres IP brokera MQTT (np. komputera z Home Assistant lub serwera Mosquitto)
const char* mqtt_server = "192.168.1.100";     

// Standardowy port komunikacyjny protokołu MQTT (domyślnie 1883)
const int   mqtt_port   = 1883;                 

// Nazwa tematu (topic) MQTT, na który publikowane będą statusy otwarcia bramy
const char* mqtt_topic  = "dom/brama/status";   

// Utworzenie klienta sieciowego TCP/IP dla ESP32
WiFiClient espClient;

// Utworzenie klienta protokołu MQTT bazującego na utworzonym połączeniu sieciowym
PubSubClient client(espClient);


// ----------------------------------------------------------------------------------------------------
// SEKCJA 2: KONFIGURACJA PINÓW FIZYCZNYCH UKŁADU ESP32
// ----------------------------------------------------------------------------------------------------
// Pin GPIO 23 sterujący sygnałem załączania modułu przekaźnika bramy
#define RELAY_PIN       23   

// Pin GPIO 16 (RX2) połączony z wyjściem RO modułu konwertera MAX485
#define RS485_RX        16   

// Pin GPIO 17 (TX2) połączony z wejściem DI modułu konwertera MAX485
#define RS485_TX        17   

// Pin GPIO 4 połączony ze zmostkowanymi liniami sterującymi DE i /RE konwertera MAX485
#define RS485_DE_RE     4    


// ----------------------------------------------------------------------------------------------------
// SEKCJA 3: DEFINICJA BAZY UPRAWNIEŃ (KARTY RFID I KODY PIN)
// ----------------------------------------------------------------------------------------------------
// Wzorcowy identyfikator UID uprawnionej karty RFID zapisany wielkimi literami w systemie szesnastkowym
const String VALID_RFID_UID = "A1B2C3D4"; 

// Kod PIN numer 1: Powoduje stałe otwarcie bramy i wysłanie wiadomości MQTT "BRAMA1"
const String PIN_ACTION_1   = "1234";      

// Kod PIN numer 2: Powoduje otwarcie bramy na 5 sekund i wysłanie wiadomości MQTT "BRAMA2"
const String PIN_ACTION_2   = "4321";      


// ----------------------------------------------------------------------------------------------------
// SEKCJA 4: MASZYNA STANÓW I ZMIENNE POMOCNICZE LOGIKI
// ----------------------------------------------------------------------------------------------------
// Typ wyliczeniowy definiujący dwa możliwe stany bezpieczeństwa systemu
enum SystemState { 
  WAIT_FOR_CARD, // Stan 0: Blokada klawiatury. Oczekiwanie na zbliżenie poprawnej karty RFID
  WAIT_FOR_PIN   // Stan 1: Karta zaakceptowana. Oczekiwanie na wpisanie 4-cyfrowego PIN-u z klawiatury
};

// Zmienna przechowująca aktualny stan systemu (początkowo stan oczekiwania na kartę)
SystemState currentState = WAIT_FOR_CARD;

// Zmienna łańcuchowa przechowująca cyfry wpisywane przez użytkownika na klawiaturze
String enteredPin = "";

// Zmienna przechowująca czas (w ms) momentu autoryzacji karty RFID (dla odliczania limitu na PIN)
unsigned long cardAuthTimestamp = 0;

// Maksymalny czas na wpisanie kodu PIN (15000 ms = 15 sekund)
const unsigned long PIN_TIMEOUT = 15000;

// Zmienna przechowująca wyliczony moment w przyszłości, w którym należy rozłączyć przekaźnik
unsigned long relayOffTimestamp = 0;

// Flaga logiczna informująca, czy aktywny jest tryb automatycznego zamykania przekaźnika po 5s
bool autoCloseRelay = false;


// ----------------------------------------------------------------------------------------------------
// FUNKCJA: sendRS485Response(String line1, String line2) - Wysyła ramkę do Arduino z treścią dla LCD
// ----------------------------------------------------------------------------------------------------
void sendRS485Response(String line1, String line2) {
  // Wypisanie informacji diagnostycznej do portu USB ESP32
  Serial.print(F("[ESP32 RS485 TX]: "));
  Serial.println("LCD:" + line1 + "|" + line2);

  // Ustawienie stanu WYSOKIEGO na pinie DE/RE - przełączenie modułu MAX485 w tryb NADAWANIA
  digitalWrite(RS485_DE_RE, HIGH);
  // Odczekanie 5 ms na ustabilizowanie napięć na magistrali
  delay(5);

  // Wysłanie ramki sformatowanej jako "LCD:Linia1|Linia2\n" przez sprzętowy port Serial2
  Serial2.println("LCD:" + line1 + "|" + line2);

  // Oczekiwanie na zakończenie fizycznej transmisji danych z bufora nadawczego UART
  Serial2.flush();

  // Ustawienie stanu NISKIEGO na pinie DE/RE - powrót w tryb ODBIORU danych z Arduino
  digitalWrite(RS485_DE_RE, LOW);
}


// ----------------------------------------------------------------------------------------------------
// FUNKCJA: setupWiFi() - Realizuje procedurę łączenia z siecią bezprzewodową Wi-Fi
// ----------------------------------------------------------------------------------------------------
void setupWiFi() {
  // Wypisanie nazwy sieci, z którą próbujemy nawiązać łączność
  Serial.print(F("[Wi-Fi] Laczenie z siecia: "));
  Serial.println(ssid);

  // Rozpoczęcie procesu łączenia z punktem dostępowym przy użyciu podanego SSID i hasła
  WiFi.begin(ssid, password);

  // Pętla blokująca wykonująca się dopóki status połączenia nie zmieni się na POŁĄCZONO (WL_CONNECTED)
  while (WiFi.status() != WL_CONNECTED) {
    // Odczekanie 500 ms pomiędzy sprawdzeniami stanu sieci
    delay(500);
    // Drukowanie kropki w Monitorze Szeregowym jako wskaźnika postępu
    Serial.print(F("."));
  }

  // Wypisanie potwierdzenia pomyślnego połączenia z siecią Wi-Fi
  Serial.println(F("\n[Wi-Fi] Polaczono!"));
  // Wypisanie przydzielonego przez serwer DHCP adresu IP
  Serial.print(F("[Wi-Fi] Przypisany adres IP: "));
  Serial.println(WiFi.localIP());
}


// ----------------------------------------------------------------------------------------------------
// FUNKCJA: reconnectMQTT() - Odnawia utracone połączenie z brokerem MQTT
// ----------------------------------------------------------------------------------------------------
void reconnectMQTT() {
  // Pętla wykonująca się dopóki klient nie uzyska stabilnego połączenia z brokerem MQTT
  while (!client.connected()) {
    // Wypisanie informacji o próbie połączenia
    Serial.print(F("[MQTT] Proba polaczenia z brokerem... "));
    // Próba nawiązania sesji MQTT z unikalnym identyfikatorem klienta "ESP32_GateController"
    if (client.connect("ESP32_GateController")) {
      // Wypisanie potwierdzenia w przypadku udanego połączenia
      Serial.println(F("SUKCES!"));
    } else {
      // Wypisanie kodu błędu zwróconego przez bibliotekę PubSubClient
      Serial.print(F("BLAD, kod stanu: "));
      Serial.print(client.state());
      // Informacja o odczekaniu 3 sekund przed kolejną próbą
      Serial.println(F(" - ponowna proba za 3s"));
      // Pauza 3000 ms przed ponownym podejściem
      delay(3000);
    }
  }
}


// ----------------------------------------------------------------------------------------------------
// FUNKCJA: processIncomingCommand(String cmd) - Główna funkcja logiki przetwarzająca ramki z Arduino
// ----------------------------------------------------------------------------------------------------
void processIncomingCommand(String cmd) {
  // Usunięcie znaków białych i znaków końca linii z otrzymanego ciągu
  cmd.trim();
  // Wypisanie surowej odebranej komendy do Monitora Szeregowego ESP32
  Serial.print(F("[ESP32 RS485 RX]: "));
  Serial.println(cmd);

  // ------------------------------------------------------------------
  // WARUNEK 1: ODEBRANO Z ARDUINO ODCZYT KARTY RFID ("RFID:...")
  // ------------------------------------------------------------------
  if (cmd.startsWith("RFID:")) {
    // Wycięcie właściwego ciągu UID (znaki od indeksu 5 do końca tekstu)
    String cardUID = cmd.substring(5);
    // Usunięcie ewentualnych spacji
    cardUID.trim();

    // Wypisanie numeru UID do celów weryfikacji
    Serial.print(F("[LOGIKA] Odebrano karte UID: "));
    Serial.println(cardUID);

    // Porównanie odebranego numeru karty z uprawnionym wzorcem zapisanym w stałej VALID_RFID_UID
    if (cardUID == VALID_RFID_UID) {
      // Wypisanie informacji o pomyślnej autoryzacji karty
      Serial.println(F("[AUTORYZACJA] Karta ZAAKCEPTOWANA. Przelaczam w stan wpisywania PIN."));
      // Przełączenie maszyny stanów w tryb oczekiwania na kod PIN
      currentState = WAIT_FOR_PIN;
      // Wyczyszczenie bufora wpisywanego PIN-u
      enteredPin = "";
      // Zapisanie aktualnego czasu millis() jako momentu startu odliczania limitu 15 sekund
      cardAuthTimestamp = millis();
      // Wysłanie rozkazu do Arduino, aby wyświetliło komunikat o poprawnej karcie i prośbę o PIN
      sendRS485Response("KARTA OK", "WPISZ PIN:");
    } else {
      // Wypisanie informacji o odrzuceniu nieuprawnionej karty
      Serial.println(F("[AUTORYZACJA] Karta ODRZUCONA (nieznany UID)!"));
      // Utrzymanie/powrót do stanu oczekiwania na poprawną kartę
      currentState = WAIT_FOR_CARD;
      // Wysłanie rozkazu do Arduino z informacją o błędzie karty i braku dostępu
      sendRS485Response("BLAD KARTY!", "BRAK DOSTEPU");
    }
  }

  // ------------------------------------------------------------------
  // WARUNEK 2: ODEBRANO KLAWISZ ("KEY:..."), GDY KARTA ZOSTAŁA UPRZEDNIO ZAAKCEPTOWANA
  // ------------------------------------------------------------------
  else if (cmd.startsWith("KEY:") && currentState == WAIT_FOR_PIN) {
    // Pobranie znaku klawisza znajdującego się na indeksie 4 ciągu (po tekście "KEY:")
    char key = cmd.charAt(4);
    // Wypisanie odebranego klawisza w Monitorze Szeregowym
    Serial.print(F("[LOGIKA] Odebrano klawisz: "));
    Serial.println(key);

    // --- PODWARUNEK A: Wciśnięto klawisz '#' oznaczający ZATWIERDZENIE KODU (ENTER) ---
    if (key == '#') {
      // Wypisanie całego skompletowanego kodu PIN do weryfikacji
      Serial.print(F("[WERYFIKACJA PIN] Wprowadzony PIN: "));
      Serial.println(enteredPin);

      // Sprawdzenie, czy wprowadzony PIN pasuje do KODU 1 ("1234")
      if (enteredPin == PIN_ACTION_1) {
        // Wypisanie informacji o wykonaniu akcji numer 1
        Serial.println(F("[AKCJA] Kod 1234 -> Przekaznik ON, publikacja MQTT: BRAMA1"));
        // Załączenie przekaźnika sterującego bramą (stan WYSOKI)
        digitalWrite(RELAY_PIN, HIGH);
        // Wyłączenie trybu automatycznego zamykania (brama pozostaje otwarta)
        autoCloseRelay = false;
        // Wysłanie komunikatu MQTT "BRAMA1" na skonfigurowany temat
        client.publish(mqtt_topic, "BRAMA1");
        // Wysłanie komunikatu do wyświetlenia na ekranie LCD Arduino
        sendRS485Response("KOD 1234 POPRAWNY", "OTWARTO BRAME");
        // Reset maszyny stanów do stanu początkowego (wymaga ponownego użycia karty)
        currentState = WAIT_FOR_CARD;
      } 
      // Sprawdzenie, czy wprowadzony PIN pasuje do KODU 2 ("4321")
      else if (enteredPin == PIN_ACTION_2) {
        // Wypisanie informacji o wykonaniu akcji numer 2
        Serial.println(F("[AKCJA] Kod 4321 -> Przekaznik ON (na 5s), publikacja MQTT: BRAMA2"));
        // Załączenie przekaźnika sterującego bramą (stan WYSOKI)
        digitalWrite(RELAY_PIN, HIGH);
        // Wyliczenie momentu wyłączenia przekaźnika: aktualny czas + 5000 milisekund (5 sekund)
        relayOffTimestamp = millis() + 5000;
        // Ustawienie flagi timera automatycznego wyłączenia na true
        autoCloseRelay = true;
        // Wysłanie komunikatu MQTT "BRAMA2" na skonfigurowany temat
        client.publish(mqtt_topic, "BRAMA2");
        // Wysłanie komunikatu do wyświetlenia na ekranie LCD Arduino
        sendRS485Response("KOD 4321 POPRAWNY", "OTWARTO (5 SEK)");
        // Reset maszyny stanów do stanu początkowego
        currentState = WAIT_FOR_CARD;
      } 
      // Jeśli wprowadzony kod nie pasuje do żadnego ze wzorców (BŁĘDNY PIN)
      else {
        // Wypisanie informacji o błędnym kodzie PIN
        Serial.println(F("[WERYFIKACJA PIN] BLAD! Niepoprawny PIN."));
        // Wysłanie komunikatu o błędzie do wyświetlenia na ekranie LCD Arduino
        sendRS485Response("ZLY KOD PIN!", "SPROBUJ PONOWNIE");
        // Zresetowanie sesji do stanu początkowego ze względów bezpieczeństwa
        currentState = WAIT_FOR_CARD;
      }
      // Wyczyszczenie zmiennej bufora PIN-u po zakończeniu weryfikacji
      enteredPin = "";
    } 
    // --- PODWARUNEK B: Wciśnięto klawisz '*' oznaczający KASOWANIE WPISANEGO KODU ---
    else if (key == '*') {
      // Wypisanie informacji o wyczyszczeniu bufora
      Serial.println(F("[LOGIKA] Skasowano bufor PIN klawiszem '*'."));
      // Skasowanie dotychczas wpisanych znaków w buforze
      enteredPin = "";
      // Wysłanie powiadomienia na ekran LCD o skasowaniu wprowadzonego PIN-u
      sendRS485Response("PIN WYCZYSZCZONY", "WPISZ PONOWNIE");
    } 
    // --- PODWARUNEK C: Wciśnięto cyfrę lub inną literę (DOPISANIE DO BUFORA) ---
    else {
      // Dopisanie naciśniętego znaku na koniec bufora tekstu
      enteredPin += key;
      // Wypisanie bieżącej długości wprowadzonego ciągu
      Serial.print(F("[LOGIKA] Dlugosc PIN-u: "));
      Serial.println(enteredPin.length());

      // Tworzenie ciągu zamaskowanego (gwiazdki '*') o długości równej liczbie wpisanych cyfr
      String stars = "";
      for (size_t i = 0; i < enteredPin.length(); i++) {
        // Dodanie pojedynczej gwiazdki dla każdego wprowadzonego znaku
        stars += "*";
      }
      // Wysłanie zamaskowanego ciągu gwiazdek na ekran LCD Arduino
      sendRS485Response("WPISZ PIN:", stars);
    }
  }
}


// ----------------------------------------------------------------------------------------------------
// GŁÓWNA FUNKCJA INICJALIZACYJNA: setup() - Wykonywana jednorazowo po włączeniu ESP32
// ----------------------------------------------------------------------------------------------------
void setup() {
  // Inicjalizacja sprzętowego portu USB (Serial) do debugowania z prędkością 115200 bodów
  Serial.begin(115200);
  // Krótka pauza 1000 ms na ustabilizowanie napięć i uruchomienie Monitora Szeregowego
  delay(1000);
  // Wyświetlenie nagłówka startowego ESP32
  Serial.println(F("\n========================================"));
  Serial.println(F("   START CENTRALKI ESP32 (MASTER)       "));
  Serial.println(F("========================================"));

  // Konfiguracja pinu przekaźnika jako cyfrowe wyjście
  pinMode(RELAY_PIN, OUTPUT);
  // Ustawienie stanu niskiego (LOW) na przekaźniku - przekaźnik wyłączony po starcie
  digitalWrite(RELAY_PIN, LOW);

  // Konfiguracja pinu sterującego kierunkiem modułu MAX485 jako wyjście
  pinMode(RS485_DE_RE, OUTPUT);
  // Ustawienie stanu LOW - domyślny tryb pracy to ODBIÓR danych z magistrali
  digitalWrite(RS485_DE_RE, LOW); 

  // Inicjalizacja sprzętowego drugiego portu szeregowego UART (Serial2) ESP32
  // Parametry: 9600 bodów, format 8 bitów danych, brak parzystości, 1 bit stopu, piny RX i TX
  Serial2.begin(9600, SERIAL_8N1, RS485_RX, RS485_TX);

  // Wywołanie procedury łączenia z siecią bezprzewodową Wi-Fi
  setupWiFi();

  // Konfiguracja parametrów serwera brokera MQTT (adres IP oraz port)
  client.setServer(mqtt_server, mqtt_port);
  
  // Informacja o pełnej gotowości systemu do pracy
  Serial.println(F("[ESP32] System gotowy do pracy. Oczekiwanie na dane z RS485..."));
}


// ----------------------------------------------------------------------------------------------------
// GŁÓWNA PĘTLA PROGRAMU: loop() - Wykonywana w nieskończoność
// ----------------------------------------------------------------------------------------------------
void loop() {
  // ------------------------------------------------------------------
  // KROK 1: UTRZYMANIE ŁĄCZNOŚCI Z BROKEREM PROTOKOŁU MQTT
  // ------------------------------------------------------------------
  // Sprawdzenie, czy połączenie z brokerem MQTT jest aktywne
  if (!client.connected()) {
    // Jeśli połączenie zostało zerwane, wywołujemy funkcję wznawiającą sesję
    reconnectMQTT();
  }
  // Obsługa wewnętrznej kolejki komunikatów i pakietów podtrzymujących połączenie MQTT (Keep-Alive)
  client.loop();

  // ------------------------------------------------------------------
  // KROK 2: NASŁUCH DANYCH PRZYCHODZĄCYCH Z MAGISTRALI RS485 OD ARDUINO
  // ------------------------------------------------------------------
  // Sprawdzenie, czy w buforze sprzętowego portu Serial2 znajdują się odebrane dane
  if (Serial2.available()) {
    // Odczytanie całej linii tekstu aż do napotkania znaku nowej linii '\n'
    String incomingData = Serial2.readStringUntil('\n');
    // Sprawdzenie, czy odebrany ciąg zawiera jakiekolwiek znaki
    if (incomingData.length() > 0) {
      // Przekazanie danych do funkcji przetwarzającej logikę weryfikacji i sterowania
      processIncomingCommand(incomingData);
    }
  }

  // ------------------------------------------------------------------
  // KROK 3: KONTROLA LIMITU CZASU NA WPISANIE KODU PIN (TIMEOUT 15 SEKUND)
  // ------------------------------------------------------------------
  // Sprawdzenie, czy system czeka na PIN ORAZ czy od autoryzacji karty minęło więcej niż 15000 ms
  if (currentState == WAIT_FOR_PIN && (millis() - cardAuthTimestamp > PIN_TIMEOUT)) {
    // Wypisanie informacji diagnostycznej o przekroczeniu czasu na wpisanie PIN-u
    Serial.println(F("[TIMEOUT] Minelo 15s na wpisanie PIN-u. Reset sesji."));
    // Cofnięcie stanu systemu do blokady (wymagane ponowne przyłożenie karty)
    currentState = WAIT_FOR_CARD;
    // Wyzerowanie bufora wpisanego dotychczas PIN-u
    enteredPin = "";
    // Wysłanie informacji na ekran LCD Arduino o wygaśnięciu limitu czasu
    sendRS485Response("CZAS MINAL!", "PRZYLOZ KARTE");
  }

  // ------------------------------------------------------------------
  // KROK 4: NIEBLOKUJĄCA OBSŁUGA AUTOMATYCZNEGO WYŁĄCZENIA PRZEKAŹNIKA (DLA KODU 4321)
  // ------------------------------------------------------------------
  // Sprawdzenie, czy aktywna jest flaga auto-zamykania ORAZ czy aktualny czas osiągnął wyznaczony znacznik
  if (autoCloseRelay && millis() >= relayOffTimestamp) {
    // Rozłączenie przekaźnika sterującego bramą (stan NISKI - LOW)
    digitalWrite(RELAY_PIN, LOW);
    // Skasowanie flagi timera automatycznego zamykania
    autoCloseRelay = false;
    // Wypisanie informacji w Monitorze Szeregowym ESP32
    Serial.println(F("[TIMER] Minelo 5s: Przekaznik wylaczony (brama zamknieta)."));
    // Wysłanie informacji na ekran LCD Arduino o zamknięciu bramy i powrocie do stanu spoczynku
    sendRS485Response("BRAMA ZAMKNIETA", "PRZYLOZ KARTE");
  }
}