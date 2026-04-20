const { Aedes } = require('aedes');
const os = require('os');
const { createServer } = require('aedes-server-factory');

const MQTT_PORT = Number(process.env.MQTT_PORT || 1883);
const WS_PORT = Number(process.env.MQTT_WS_PORT || 8083);

function getIpv4Addresses() {
  const interfaces = os.networkInterfaces();
  const out = [];

  Object.values(interfaces).forEach((items) => {
    (items || []).forEach((item) => {
      if (!item || item.family !== 'IPv4' || item.internal) {
        return;
      }
      if (!out.includes(item.address)) {
        out.push(item.address);
      }
    });
  });

  return out;
}

async function main() {
  const aedes = await Aedes.createBroker();
  const mqttServer = createServer(aedes);
  const wsServer = createServer(aedes, { ws: true });

  aedes.on('client', (client) => {
    console.log(`[broker] client connected: ${client ? client.id : '--'}`);
  });

  aedes.on('clientDisconnect', (client) => {
    console.log(`[broker] client disconnected: ${client ? client.id : '--'}`);
  });

  aedes.on('publish', (packet, client) => {
    if (!client || !packet || !packet.topic) {
      return;
    }
    console.log(`[broker] publish from=${client.id} topic=${packet.topic}`);
  });

  mqttServer.listen(MQTT_PORT, '0.0.0.0', () => {
    console.log(`[broker] MQTT TCP listening on 0.0.0.0:${MQTT_PORT}`);
  });

  wsServer.listen(WS_PORT, '0.0.0.0', () => {
    console.log(`[broker] MQTT WebSocket listening on 0.0.0.0:${WS_PORT}`);
    console.log('[broker] LAN IPv4 addresses:');
    getIpv4Addresses().forEach((ip) => {
      console.log(`  mqtt://${ip}:${MQTT_PORT}`);
      console.log(`  ws://${ip}:${WS_PORT}`);
    });
  });

  function shutdown() {
    console.log('[broker] shutting down...');
    wsServer.close(() => {});
    mqttServer.close(() => {});
    aedes.close(() => {
      process.exit(0);
    });
  }

  process.on('SIGINT', shutdown);
  process.on('SIGTERM', shutdown);
}

main().catch((err) => {
  console.error('[broker] startup failed:', err);
  process.exit(1);
});
