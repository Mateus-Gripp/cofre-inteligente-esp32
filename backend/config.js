import dotenv from "dotenv";
import path from "node:path";
import { fileURLToPath } from "node:url";

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);

dotenv.config({ path: path.resolve(__dirname, "../.env") });
dotenv.config();

class Config {
  static PORT = Number(process.env.PORT || 3000);

  static API_TOKEN = process.env.API_TOKEN;
  static OWNER_PHONE = process.env.OWNER_PHONE;
  static SMS_PROVIDER = process.env.SMS_PROVIDER || "twilio";
  static TWILIO_ACCOUNT_SID = process.env.TWILIO_ACCOUNT_SID;
  static TWILIO_AUTH_TOKEN = process.env.TWILIO_AUTH_TOKEN;
  static TWILIO_PHONE_NUMBER = process.env.TWILIO_PHONE_NUMBER || process.env.TWILIO_FROM;

  static validateTwilioConfig() {
    return Boolean(
      this.TWILIO_ACCOUNT_SID &&
      this.TWILIO_AUTH_TOKEN &&
      this.TWILIO_PHONE_NUMBER
    );
  }

  static getMissingTwilioCredentials() {
    const missing = [];

    if (!this.TWILIO_ACCOUNT_SID) {
      missing.push("TWILIO_ACCOUNT_SID");
    }

    if (!this.TWILIO_AUTH_TOKEN) {
      missing.push("TWILIO_AUTH_TOKEN");
    }

    if (!this.TWILIO_PHONE_NUMBER) {
      missing.push("TWILIO_PHONE_NUMBER");
    }

    return missing;
  }
}

export default Config;
