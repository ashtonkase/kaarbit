# KAARBIT Production VPS Deployment (`api.kaarbit.ng`)

Turnkey Docker Compose bundle for running the C++ Control Plane (`server`), PostgreSQL 16 (with automatic schema migrations from `../../sql`), Redis 7, Caddy (automatic Let's Encrypt HTTPS + WebSocket `/ws`), and `coturn` (STUN/TURN for WebRTC P2P NAT traversal) on Ubuntu 22.04 / 24.04.

## 5-Step Deployment Checklist

1. **Point DNS `A` Records:**
   - `api.kaarbit.ng` -> `<YOUR_VPS_PUBLIC_IP>`
   - `turn.kaarbit.ng` -> `<YOUR_VPS_PUBLIC_IP>`

2. **Bootstrap the VPS (Docker + UFW + `.env`):**
   ```bash
   sudo bash deploy/vps/setup_vps.sh
   ```
   This installs Docker & Compose, opens ports `22`, `80`, `443`, `3478`, `5349`, and `49152:49252/udp`, and creates `deploy/vps/.env` with generated random secrets.

3. **Add Payment Keys to `deploy/vps/.env`:**
   - Set `KAARBIT_PAYSTACK_SECRET_KEY` and `KAARBIT_PAYSTACK_PUBLIC_KEY` (and verify `ACME_EMAIL`, `API_DOMAIN`, `TURN_DOMAIN`, `VPS_PUBLIC_IP`).

4. **Launch the Stack:**
   ```bash
   cd deploy/vps
   docker compose up -d --build
   ```
   PostgreSQL automatically runs `sql/001_*.sql` through `sql/009_*.sql` on first boot, and Caddy provisions TLS certificates for `api.kaarbit.ng`.

5. **Verify Live Endpoints:**
   - Control Plane HTTP: `curl -fsS https://api.kaarbit.ng/api/config/public`
   - WebSocket `/ws`: verify `wss://api.kaarbit.ng/ws` upgrades cleanly from the KAARBIT client.
   - `coturn` STUN/TURN: verify `turn.kaarbit.ng:3478` responds to STUN binding requests.
