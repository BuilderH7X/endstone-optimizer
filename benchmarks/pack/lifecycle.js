import { system, world } from "@minecraft/server";
import { channel, entityType } from "./config.js";

let timer;
let calls = 0;
let results = 0;
let errors = 0;
let checksum = 0;

function emit(state) {
    console.warn(["EO_BENCH", channel, state, calls, results, errors, checksum, 0, 0].join(" "));
}

function stop(state) {
    if (timer !== undefined) system.clearRun(timer);
    timer = undefined;
    emit(state);
}

function exercise() {
    let actor;
    try {
        const dimension = world.getDimension("overworld");
        const x = calls % 8;
        const z = Math.floor(calls / 8) % 8;
        const surface = dimension.getTopmostBlock({ x, z });
        if (!surface) throw Error("Missing benchmark surface");
        const y = surface.y + 2;
        actor = dimension.spawnEntity(entityType, { x: x + .5, y, z: z + .5 });
        actor.setDynamicProperty("eobench_checked", calls);
        actor.teleport({ x: x + 1.5, y, z: z + .5 });
        actor.applyDamage(1);
        if (!actor.isValid || actor.getDynamicProperty("eobench_checked") !== calls ||
            Math.abs(actor.location.x - x - 1.5) > .1) throw Error("Lifecycle invariant failed");
        actor.remove();
        actor = undefined;
        results++;
        checksum = (Math.imul(checksum, 31) + x + z + 1) >>> 0;
    } catch {
        errors++;
    } finally {
        try { if (actor?.isValid) actor.remove(); } catch { errors++; }
    }
    calls++;
}

system.afterEvents.scriptEventReceive.subscribe(({ id, message, sourceType }) => {
    if (id !== "eobench:" + channel || sourceType !== "Server") return;
    const [verb, budgetText, ticksText] = message.trim().split(/ +/);
    if (verb === "stop") stop("stopped");
    if (verb === "mark" && timer !== undefined) emit("marked");
    if (verb !== "start" || timer !== undefined) return;
    const budget = Number(budgetText);
    let ticks = Number(ticksText);
    if (!Number.isInteger(budget) || budget < 1 || budget > 8 ||
        !Number.isInteger(ticks) || ticks < 1 || ticks > 12000) return;
    calls = results = errors = checksum = 0;
    emit("started");
    timer = system.runInterval(() => {
        for (let i = 0; i < budget; i++) exercise();
        if (--ticks === 0) stop("expired");
    });
});
