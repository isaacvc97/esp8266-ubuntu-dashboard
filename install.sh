#!/usr/bin/env bash
set -e

SCRIPT_SRC="${1:-server.py}"
APP_DIR="$HOME/.local/share/esp-dashboard"
CONFIG_DIR="$HOME/.config/esp-dashboard"
ENV_FILE="$CONFIG_DIR/.env"
SYSTEMD_USER_DIR="$HOME/.config/systemd/user"
SERVICE_FILE="$SYSTEMD_USER_DIR/esp-dashboard.service"

echo "=== Instalando esp-dashboard en Ubuntu ==="

mkdir -p "$APP_DIR" "$CONFIG_DIR" "$SYSTEMD_USER_DIR" "$HOME/proyectos"

if [ -f "$SCRIPT_SRC" ]; then
  cp "$SCRIPT_SRC" "$APP_DIR/server.py"
  echo "Script copiado a $APP_DIR/server.py"
elif [ ! -f "$APP_DIR/server.py" ]; then
  echo "Aviso: no se encontro '$SCRIPT_SRC'. Guarda tu codigo en $APP_DIR/server.py antes de iniciar el servicio."
fi

if [ ! -f "$ENV_FILE" ]; then
  cat > "$ENV_FILE" <<'EOF'
# Configuracion de esp-dashboard
SERVER_HOST=0.0.0.0
SERVER_PORT=5000

# Rutas locales
PROJECTS_DIR=~/proyectos
OPENCODE_DIR=~/.local/share/opencode

# Gmail IMAP (usa una App Password de Google, no tu clave normal)
IMAP_HOST=imap.gmail.com
IMAP_USER=tu_correo@gmail.com
IMAP_PASS=PON_AQUI_TU_APP_PASSWORD

# Google Calendar (.ics privado)
GOOGLE_CAL_ICS_URL=

# Clima (Playas, Guayas)
WEATHER_LAT=-2.6319
WEATHER_LON=-80.3881
WEATHER_CACHE_TTL=600

# Intervalos de cache (segundos)
MAIL_CACHE_TTL=45
CAL_CACHE_TTL=45
EOF
  chmod 600 "$ENV_FILE"
  echo "Creado $ENV_FILE (permisos 600). Editalo con tus credenciales."
else
  echo "Conservando $ENV_FILE existente."
fi

if [ ! -d "$APP_DIR/.venv" ]; then
  python3 -m venv "$APP_DIR/.venv"
fi

"$APP_DIR/.venv/bin/pip" install --upgrade pip
"$APP_DIR/.venv/bin/pip" install flask requests

if command -v apt >/dev/null 2>&1; then
  if ! command -v playerctl >/dev/null 2>&1; then
    echo "Instalando playerctl para control multimedia (requiere sudo)..."
    sudo apt update && sudo apt install -y playerctl || echo "Aviso: no se pudo instalar playerctl automaticamente."
  fi
fi

cat > "$SERVICE_FILE" <<EOF
[Unit]
Description=ESP8266 Dashboard Backend (Flask)
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
WorkingDirectory=$APP_DIR
EnvironmentFile=$ENV_FILE
Environment=PYTHONUNBUFFERED=1
Environment=DISPLAY=:0
Environment=XDG_RUNTIME_DIR=/run/user/%U
ExecStart=$APP_DIR/.venv/bin/python $APP_DIR/server.py
Restart=always
RestartSec=5

[Install]
WantedBy=default.target
EOF

if command -v systemctl >/dev/null 2>&1; then
  systemctl --user daemon-reload
  systemctl --user enable --now esp-dashboard.service || echo "Aviso: inicia el servicio con: systemctl --user start esp-dashboard.service"
  if command -v loginctl >/dev/null 2>&1; then
    sudo loginctl enable-linger "$USER" || echo "Aviso: no se pudo activar linger automaticamente."
  fi
fi

echo ""
echo "=== Instalacion completada ==="
echo "1. Edita tus claves en: $ENV_FILE"
echo "2. Reinicia el servicio tras editar .env: systemctl --user restart esp-dashboard.service"
echo "3. Revisa logs en tiempo real: journalctl --user -u esp-dashboard.service -f"
echo ""
echo "Librerias necesarias en Arduino IDE (Library Manager):"
echo "  - Adafruit GFX Library"
echo "  - Adafruit SSD1306"
echo "  - ArduinoJson"
