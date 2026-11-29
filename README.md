# ESP8266 OLED Dashboard + Ubuntu Backend

Mini *dashboard* de escritorio basado en **IDEASPARK ESP8266 NodeMCU (ESP-12E, CH340)** con pantalla **OLED SSD1306 (128x64, franja amarilla superior y celeste inferior)** y backend en **Ubuntu** (`Flask`).

## Hardware y pines

* **OLED I2C:** `SDA = GPIO12 (D6)`, `SCL = GPIO14 (D5)`, dirección `0x3C`
* **Botón Siguiente / Submenú:** `D7 (GPIO13)` a `GND` (usa `INPUT_PULLUP`)
* **Botón Seleccionar / Acción:** `D2 (GPIO4)` a `GND` (usa `INPUT_PULLUP`)
* **Batería LiPo 3.7 V (opcional):** divisor con resistencia de `100 kΩ` en serie hacia `A0` (no conectar `4.2 V` directo a `A0`)

## Vistas y funciones

1. **OpenCode:** muestra tokens, contexto estimado, modelo y submenú de carpetas en `~/proyectos` para abrir `opencode` en terminal.
2. **Correo (Gmail IMAP):** muestra correos no leídos, recibidos hoy, remitente y asunto; al seleccionar abre Gmail.
3. **Agenda (Google Calendar `.ics`):** muestra hora del próximo evento, cantidad de eventos de hoy y *popup* automático cuando falta poco para un evento.
4. **Clima (Open-Meteo):** muestra temperatura, estado, probabilidad de lluvia a 3 horas e icono gráfico; al seleccionar abre la búsqueda de clima.
5. **Media (`playerctl`):** muestra estado (`Reproduciendo` / `Pausado`), título y artista; permanece fija mientras hay reproducción activa y permite `Play/Pausa`.
6. **Pomodoro:** ciclos de `25:00` de trabajo y `05:00` de descanso con alerta de descanso.
7. **Equipo:** muestra IP del ESP8266, señal WiFi (`dBm`), antigüedad de lectura y porcentaje de batería.
8. **OTA:** muestra IP y *hostname* para subir actualizaciones de firmware por WiFi desde VS Code / PlatformIO o Arduino IDE.

## Instalación rápida

```bash
rm -rf ~/.local/share/esp-dashboard/.venv .venv
chmod +x install.sh
./install.sh server.py
nano ~/.config/esp-dashboard/.env
systemctl --user restart esp-dashboard.service
