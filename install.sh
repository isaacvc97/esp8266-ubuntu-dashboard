#!/usr/bin/env bash
set -e

echo "=== Instalando dependencias de esp-dashboard en Ubuntu ==="

mkdir -p ~/.config/esp-dashboard ~/proyectos

if [ ! -d ".venv" ]; then
  python3 -m venv .venv
fi

source .venv/bin/activate
pip install --upgrade pip
pip install flask requests

if command -v apt >/dev/null 2>&1; then
  if ! command -v playerctl >/dev/null 2>&1; then
    echo "Instalando playerctl para control multimedia (requiere sudo)..."
    sudo apt update && sudo apt install -y playerctl || echo "Aviso: no se pudo instalar playerctl automaticamente."
  fi
fi

echo ""
echo "=== Dependencias Python listas ==="
echo "Librerias necesarias en Arduino IDE (Library Manager):"
echo "  - Adafruit GFX Library"
echo "  - Adafruit SSD1306"
echo "  - ArduinoJson"
echo ""
echo "Para iniciar el servidor:"
echo "  source .venv/bin/activate"
echo "  IMAP_USER=\"tu@gmail.com\" IMAP_PASS=\"tu_app_password\" GOOGLE_CAL_ICS_URL=\"https://.../basic.ics\" python3 server.py"
