#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ENV_FILE="${SCRIPT_DIR}/.env"
ENV_EXAMPLE="${SCRIPT_DIR}/.env.example"

echo "=== KAARBIT VPS Bootstrap (Ubuntu 22.04/24.04) ==="

if [[ $EUID -ne 0 ]]; then
  echo "Please run as root (e.g. sudo bash setup_vps.sh)." >&2
  exit 1
fi

# 1. Install Docker Engine & Compose plugin if missing
if ! command -v docker >/dev/null 2>&1; then
  echo "[1/4] Installing Docker Engine and Compose plugin..."
  apt-get update
  apt-get install -y --no-install-recommends ca-certificates curl gnupg openssl ufw
  install -m 0755 -d /etc/apt/keyrings
  curl -fsSL https://download.docker.com/linux/ubuntu/gpg | gpg --dearmor -o /etc/apt/keyrings/docker.gpg
  chmod a+r /etc/apt/keyrings/docker.gpg
  . /etc/os-release
  echo \
    "deb [arch=$(dpkg --print-architecture) signed-by=/etc/apt/keyrings/docker.gpg] https://download.docker.com/linux/ubuntu ${VERSION_CODENAME} stable" \
    > /etc/apt/sources.list.d/docker.list
  apt-get update
  apt-get install -y docker-ce docker-ce-cli containerd.io docker-buildx-plugin docker-compose-plugin
else
  echo "[1/4] Docker already installed."
  apt-get update && apt-get install -y --no-install-recommends openssl ufw
fi

# 2. Configure UFW firewall
echo "[2/4] Configuring UFW firewall (22, 80, 443, 3478, 5349, 49152:49252/udp)..."
ufw allow 22/tcp
ufw allow 80/tcp
ufw allow 443/tcp
ufw allow 443/udp
ufw allow 3478/tcp
ufw allow 3478/udp
ufw allow 5349/tcp
ufw allow 5349/udp
ufw allow 49152:49252/udp
ufw --force enable

# 3. Detect public IPv4
PUBLIC_IP="$(curl -fsS -4 https://ifconfig.me || curl -fsS -4 https://api.ipify.org || echo 'YOUR_VPS_PUBLIC_IP')"

# 4. Initialize .env with generated random secrets if absent
if [[ ! -f "${ENV_FILE}" ]]; then
  echo "[3/4] Creating ${ENV_FILE} from .env.example with generated secrets..."
  cp "${ENV_EXAMPLE}" "${ENV_FILE}"
  PG_PASS="$(openssl rand -hex 24)"
  ADM_KEY="$(openssl rand -hex 32)"
  JWT_SEC="$(openssl rand -hex 32)"
  PAD_SEC="$(openssl rand -hex 24)"
  TRN_PASS="$(openssl rand -hex 24)"
  sed -i "s|CHANGE_ME_STRONG_POSTGRES_PASSWORD|${PG_PASS}|g" "${ENV_FILE}"
  sed -i "s|CHANGE_ME_STRONG_ADMIN_KEY|${ADM_KEY}|g" "${ENV_FILE}"
  sed -i "s|CHANGE_ME_STRONG_JWT_SECRET|${JWT_SEC}|g" "${ENV_FILE}"
  sed -i "s|CHANGE_ME_PADDLE_WEBHOOK_SECRET|${PAD_SEC}|g" "${ENV_FILE}"
  sed -i "s|CHANGE_ME_STRONG_TURN_PASSWORD|${TRN_PASS}|g" "${ENV_FILE}"
  sed -i "s|203.0.113.10|${PUBLIC_IP}|g" "${ENV_FILE}"
  chmod 600 "${ENV_FILE}"
else
  echo "[3/4] ${ENV_FILE} already exists; keeping existing values."
fi

echo "[4/4] Bootstrap complete!"
echo ""
echo "=== REQUIRED DNS RECORDS ==="
echo "Create the following DNS 'A' records pointing to ${PUBLIC_IP}:"
echo "  api.kaarbit.ng   ->  ${PUBLIC_IP}"
echo "  turn.kaarbit.ng  ->  ${PUBLIC_IP}"
echo ""
echo "=== NEXT STEPS ==="
echo "1. Edit ${ENV_FILE} and set your live KAARBIT_PAYSTACK_SECRET_KEY / KAARBIT_PAYSTACK_PUBLIC_KEY."
echo "2. Launch the production stack:"
echo "     cd ${SCRIPT_DIR} && docker compose up -d --build"
echo "3. Verify health:"
echo "     curl -fsS https://api.kaarbit.ng/api/config/public"
