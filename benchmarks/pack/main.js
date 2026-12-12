import { system, world } from "@minecraft/server";
import { mode, channel, entityType } from "./config.js";

let task;
let running = false;
let calls = 0;
let results = 0;
let failures = 0;
let checksum = 0;
let remaining = 0;
let weight = 1;
let sequence = 0;
let pending = 0;
let session = 0;
let dimensionReference;
const dimensionIds = ["overworld", "nether", "the_end"];
const owned = [];

function cleanup() {
    running = false;
    session++;
    pending = 0;
    dimensionReference = undefined;
    if (task !== undefined) system.clearRun(task);
    task = undefined;
    for (const entity of owned.splice(0)) {
        try { if (entity.isValid) entity.remove(); } catch { failures++; }
    }
}

function emit(phase) {
    console.warn(`EO_BENCH ${channel} ${phase} ${calls} ${results} ${failures} ${checksum} ${owned.length} ${pending}`);
}

function perform() {
    switch (mode) {
    case "query-empty-result":
    case "query-radius":
    case "query-box":
    case "query-moving-centre":
    case "query-large-result": {
        const dimension = dimensionReference;
        const offset = mode === "query-moving-centre" ? (sequence++ % 5 - 2) * 16 : 0;
        const location = { x: offset, y: 72, z: 0 };
        const query = mode === "query-empty-result" ? { type: "minecraft:player" } :
            mode === "query-large-result" ? { type: "minecraft:chicken" } :
            mode === "query-box" ? { location: { x: -16, y: -64, z: -16 }, volume: { x: 32, y: 384, z: 32 },
                                    type: "minecraft:chicken" } :
            { location, maxDistance: 32, type: "minecraft:chicken" };
        const batch = dimension.getEntities(query);
        results += batch.length;
        checksum = (Math.imul(checksum, 31) + batch.length) >>> 0;
        break;
    }
    case "dimension-repeated":
    case "dimension-reused":
    case "dimension-multi": {
        const dimension = mode === "dimension-reused" ? dimensionReference :
            world.getDimension(mode === "dimension-multi" ? dimensionIds[sequence++ % 3] : "overworld");
        const result = dimension.id;
        if (result) results++;
        checksum = (Math.imul(checksum, 31) + result.length) >>> 0;
        break;
    }
    case "entity-query": {
        const dimension = world.getDimension("overworld");
        const index = sequence++ % 4;
        const query = index === 0 ? {} : index === 1 ? { type: "minecraft:player" } :
            { location: { x: 0, y: 70, z: 0 }, maxDistance: index === 2 ? 16 : 64 };
        results += dimension.getEntities(query).length;
        break;
    }
    case "script-computation":
        for (let i = 0; i < 1024; i++) checksum = (Math.imul(checksum ^ i, 1664525) + 1013904223) >>> 0;
        results++;
        break;
    case "block-query": {
        const dimension = world.getDimension("overworld");
        const offset = sequence++ % 16;
        // The runner establishes a ticking area centered at the origin.
        const x = sequence % 3 === 0 ? 0 : sequence % 3 === 1 ? offset : offset * 3 - 24;
        if (dimension.getBlock({ x, y: 64, z: 0 })) results++;
        break;
    }
    case "scheduler-stress": {
        const sessionAtSchedule = session;
        pending++;
        system.run(() => {
            if (sessionAtSchedule !== session) return;
            pending--;
            results++;
        });
        break;
    }
    case "custom-entity-ai":
        if (owned.length < Math.min(weight, 250)) {
            const dimension = world.getDimension("overworld");
            const index = owned.length;
            const x = index % 16;
            const z = Math.floor(index / 16);
            const surface = dimension.getTopmostBlock({ x, z });
            if (!surface) throw Error("Benchmark chunk unavailable");
            const entity = dimension.spawnEntity(entityType, { x: x + .5, y: surface.y + 1, z: z + .5 });
            owned.push(entity);
            results++;
        }
        break;
    case "mixed-workload": {
        const dimension = world.getDimension("overworld");
        results += dimension.getEntities({ location: { x: 0, y: 64, z: 0 }, maxDistance: 32 }).length;
        if (dimension.getBlock({ x: 0, y: 64, z: 0 })) results++;
        for (let i = 0; i < 128; i++) checksum = (Math.imul(checksum ^ i, 1664525) + 1013904223) >>> 0;
        if (!owned.length) {
            const surface = dimension.getTopmostBlock({ x: 0, z: 0 });
            if (surface) owned.push(dimension.spawnEntity(entityType, { x: .5, y: surface.y + 1, z: .5 }));
        }
        break;
    }
    }
    calls++;
}

system.afterEvents.scriptEventReceive.subscribe(({ id, message, sourceType }) => {
    if (id !== `eobench:${channel}` || sourceType !== "Server") return;
    const [action, rawWeight, ticks] = message.trim().split(/ +/);
    if (action === "stop") {
        emit("stopped");
        cleanup();
    } else if (action === "mark" && running) {
        emit("marked");
    } else if (action === "start" && !running) {
        const requestedWeight = Number(rawWeight);
        const duration = Number(ticks);
        const limit = mode === "custom-entity-ai" ? 250 : 64;
        if (!Number.isInteger(requestedWeight) || requestedWeight < 1 || requestedWeight > limit ||
            !Number.isInteger(duration) || duration < 1 || duration > 12000) return;
        if (mode === "dimension-reused" || mode.startsWith("query-"))
            dimensionReference = world.getDimension("overworld");
        weight = requestedWeight;
        remaining = duration;
        calls = results = failures = checksum = sequence = 0;
        running = true;
        emit("started");
        task = system.runInterval(() => {
            const budget = mode === "custom-entity-ai" ? Math.min(8, weight) : weight;
            for (let i = 0; i < budget; i++) {
                try { perform(); } catch { failures++; }
            }
            if (--remaining === 0) {
                emit("expired");
                cleanup();
            }
        });
    }
});
