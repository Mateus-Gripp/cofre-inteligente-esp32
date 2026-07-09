import express from "express";
import crypto from "node:crypto";
import Config from "./config.js";
import { SMSServiceFactory } from "./services/smsService.js";

const app = express();
// Limite duro de payload: o ESP32 manda <200 bytes; 4 KB cobre folga sem
// abrir espaco pra abuso de memoria caso o endpoint vaze.
app.use(express.json({ limit: "4kb" }));

const smsService = SMSServiceFactory.createFromConfig(Config);

if (!smsService || !Config.OWNER_PHONE || !Config.API_TOKEN) {
  console.error("Configuracao obrigatoria ausente no .env");
  process.exit(1);
}

// Pre-computa o buffer do token esperado para timingSafeEqual.
const EXPECTED_TOKEN_BUFFER = Buffer.from(Config.API_TOKEN, "utf8");
const BEARER_PATTERN = /^Bearer\s+(.+)$/i;

const ALLOWED_EVENT_TYPES = new Set([
  "TOO_MANY_ATTEMPTS",
  "LIGHT_DROP_INTRUSION",
  "SAFE_OPENED",
  "INTRUSION_DETECTED",
]);

const DEVICE_ID_PATTERN = /^[\w-]{1,32}$/;

function isAuthorized(authHeader) {
  if (typeof authHeader !== "string") return false;
  const match = authHeader.match(BEARER_PATTERN);
  if (!match) return false;
  const provided = Buffer.from(match[1].trim(), "utf8");
  // Tamanhos diferentes vazariam via excecao do timingSafeEqual.
  if (provided.length !== EXPECTED_TOKEN_BUFFER.length) return false;
  return crypto.timingSafeEqual(provided, EXPECTED_TOKEN_BUFFER);
}

app.get("/health", (_req, res) => {
  res.json({ ok: true, service: "cofre-backend" });
});

app.post("/event", async (req, res) => {
  try {
    if (!isAuthorized(req.headers.authorization)) {
      return res.status(401).json({ ok: false, error: "unauthorized" });
    }

    const {
      eventType,
      deviceId = "cofre-esp32c3",
      attempts = 0,
      timestamp = new Date().toISOString(),
      uptimeMs = null,
    } = req.body ?? {};

    if (!ALLOWED_EVENT_TYPES.has(eventType)) {
      return res.status(400).json({ ok: false, error: "invalid_event_type" });
    }

    if (typeof deviceId !== "string" || !DEVICE_ID_PATTERN.test(deviceId)) {
      return res.status(400).json({ ok: false, error: "invalid_device_id" });
    }

    if (!Number.isInteger(attempts) || attempts < 0 || attempts > 10000) {
      return res.status(400).json({ ok: false, error: "invalid_attempts" });
    }

    const body = buildSmsMessage({ eventType, deviceId, attempts, timestamp, uptimeMs });

    const result = await smsService.send({
      toPhone: Config.OWNER_PHONE,
      message: body,
    });

    return res.json({
      ok: true,
      sid: result.messageSid,
      eventType,
    });
  } catch (error) {
    console.error("Erro ao enviar SMS:", error);
    return res.status(500).json({
      ok: false,
      error: "failed_to_send_sms",
    });
  }
});

function buildSmsMessage({ eventType, deviceId, attempts, timestamp, uptimeMs }) {
  const suffix = uptimeMs === null ? ` em ${timestamp}.` : ` em ${timestamp} (uptime ${uptimeMs} ms).`;

  switch (eventType) {
    case "SAFE_OPENED":
      return `[COFRE ${deviceId}] Acesso liberado: senha correta digitada e fechadura aberta${suffix}`;

    case "TOO_MANY_ATTEMPTS":
      return `[COFRE ${deviceId}] BLOQUEADO: ${attempts} tentativas seguidas de senha incorreta. Sistema travado por 20 segundos${suffix}`;

    case "LIGHT_DROP_INTRUSION":
      return `[COFRE ${deviceId}] SUSPEITA: o cofre esta destravado e o ambiente ficou escuro (brilho=${attempts}). Possivel tentativa de ocultar acao das cameras${suffix}`;

    case "INTRUSION_DETECTED":
      return `[COFRE ${deviceId}] VIOLACAO: porta aberta sem autorizacao ativa, possivel invasao fisica${suffix}`;

    default:
      // Inalcançavel: ALLOWED_EVENT_TYPES protege a entrada. Se cair aqui,
      // alguem adicionou ao Set sem adicionar o case correspondente.
      throw new Error(`eventType sem template: ${eventType}`);
  }
}

app.listen(Config.PORT, () => {
  console.log(`Backend rodando na porta ${Config.PORT}`);
});
