import { system } from "@minecraft/server";
import { mode, channel } from "./config.js";

const record = Object.freeze({
    name: "fixture", version: 1,
    rules: Object.freeze(Array.from({ length: 24 }, (_, index) =>
        Object.freeze({ key: `rule-${index}`, enabled: index % 2 === 0, priority: index }))),
});
let timer;
let calls = 0;
let results = 0;
let checksum = 0;

function emit(phase) {
    console.warn(`EO_BENCH ${channel} ${phase} ${calls} ${results} 0 ${checksum} 0 0`);
}

system.afterEvents.scriptEventReceive.subscribe(({ id, message, sourceType }) => {
    if (id !== `eobench:${channel}` || sourceType !== "Server") return;
    const [action, rawWeight, rawTicks] = message.trim().split(/ +/);
    if (action === "stop") {
        if (timer !== undefined) system.clearRun(timer);
        timer = undefined;
        emit("stopped");
    } else if (action === "mark" && timer !== undefined) {
        emit("marked");
    } else if (action === "start" && timer === undefined) {
        const weight = Number(rawWeight);
        let ticks = Number(rawTicks);
        if (!Number.isInteger(weight) || weight < 1 || weight > 64 ||
            !Number.isInteger(ticks) || ticks < 1 || ticks > 12000) return;
        const prepared = mode === "json-reused" ? JSON.stringify(record) : undefined;
        calls = results = checksum = 0;
        emit("started");
        timer = system.runInterval(() => {
            for (let index = 0; index < weight; ++index) {
                const serialized = prepared ?? JSON.stringify(record);
                for (let byte = 0; byte < serialized.length; ++byte) {
                    checksum = (Math.imul(checksum, 31) + serialized.charCodeAt(byte)) >>> 0;
                }
                calls++;
                results += serialized.length;
            }
            if (--ticks === 0) {
                emit("expired");
                system.clearRun(timer);
                timer = undefined;
            }
        });
    }
});
