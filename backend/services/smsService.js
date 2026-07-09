import twilio from "twilio";

const E164_PATTERN = /^\+[1-9]\d{1,14}$/;

function validatePhoneNumber(phoneNumber) {
  if (!E164_PATTERN.test(phoneNumber)) {
    throw new Error(`Numero de telefone invalido: ${phoneNumber}. Use formato E.164.`);
  }
}

export class TwilioSMSService {
  constructor({ accountSid, authToken, fromPhone }) {
    if (!accountSid || !authToken || !fromPhone) {
      throw new Error("Credenciais Twilio incompletas");
    }

    validatePhoneNumber(fromPhone);

    this.accountSid = accountSid;
    this.fromPhone = fromPhone;
    this.client = twilio(accountSid, authToken);

    console.log(`Twilio inicializado para ${fromPhone}`);
  }

  async send({ toPhone, message }) {
    validatePhoneNumber(toPhone);

    const result = await this.client.messages.create({
      body: message,
      from: this.fromPhone,
      to: toPhone,
    });

    return {
      success: true,
      messageSid: result.sid,
      status: result.status,
      to: toPhone,
      from: this.fromPhone,
    };
  }
}

export class MockSMSService {
  constructor() {
    console.log("MockSMSService ativo - nenhum SMS real sera enviado");
  }

  async send({ toPhone, message }) {
    const fakeSid = `MOCK_${Date.now()}`;
    console.log("=================================================");
    console.log(`[MOCK SMS] sid=${fakeSid}`);
    console.log(`[MOCK SMS] to=${toPhone}`);
    console.log(`[MOCK SMS] body=${message}`);
    console.log("=================================================");

    return {
      success: true,
      messageSid: fakeSid,
      status: "mock",
      to: toPhone,
      from: "mock",
    };
  }
}

export class SMSServiceFactory {
  static createFromConfig(config) {
    const provider = (config.SMS_PROVIDER || "twilio").toLowerCase();

    if (provider === "mock") {
      return new MockSMSService();
    }

    if (!config.validateTwilioConfig()) {
      const missing = config.getMissingTwilioCredentials();
      console.warn(`Credenciais Twilio incompletas: ${missing.join(", ")}`);
      return null;
    }

    try {
      return new TwilioSMSService({
        accountSid: config.TWILIO_ACCOUNT_SID,
        authToken: config.TWILIO_AUTH_TOKEN,
        fromPhone: config.TWILIO_PHONE_NUMBER,
      });
    } catch (error) {
      console.error("Erro ao criar servico SMS:", error.message);
      return null;
    }
  }
}
