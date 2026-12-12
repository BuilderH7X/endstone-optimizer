import { ItemStack, system, world } from "@minecraft/server";
import { channel, mode } from "./config.js";

let timer;
let generation = 0;
let calls = 0;
let results = 0;
let failures = 0;
let checksum = 0;
const dimensions = ["overworld", "nether", "the_end"];
const add = (value, index) => {
    results++;
    // Mix the sequence number without depending on callback delivery order.
    checksum = (checksum + Math.imul(index + 1, value)) >>> 0;
};

function exercise(index) {
    const kind = mode === "script-mixed"
        ? ["script-dimension", "script-entity", "script-block", "script-properties", "script-items", "script-callback"][index % 6]
        : mode;
    if (kind === "script-dimension") {
        const id = dimensions[index % dimensions.length];
        const first = world.getDimension(id);
        const second = world.getDimension(id);
        const other = world.getDimension(dimensions[(index + 1) % dimensions.length]);
        const sameReference = Object.is(first, second);
        if (first.id !== "minecraft:" + id || second.id !== first.id || first.id === other.id ||
            Object.is(first, other)) throw Error("Dimension identity");
        let rejected = false;
        try { world.getDimension("eobench_missing"); } catch { rejected = true; }
        if (!rejected) throw Error("Invalid dimension accepted");
        add(sameReference ? 2 : 1, index);
    } else if (kind === "script-entity") {
        const actors = world.getDimension("overworld").getEntities({ type: "minecraft:chicken" });
        if (new Set(actors.map(actor => actor.id)).size !== actors.length ||
            actors.some(actor => !actor.isValid || actor.typeId !== "minecraft:chicken"))
            throw Error("Entity conversion");
        add(actors.length + 1, index);
    } else if (kind === "script-block") {
        const dimension = world.getDimension("overworld");
        const top = dimension.getTopmostBlock({ x: 8, z: 8 });
        const block = top && dimension.getBlock(top.location);
        if (!block || block.typeId !== top.typeId || block.location.y !== top.location.y)
            throw Error("Block conversion");
        const item = new ItemStack("minecraft:diamond_sword");
        const durability = item.getComponent("minecraft:durability");
        if (!durability || durability.damage !== 0 || durability.maxDurability <= 0)
            throw Error("Component conversion");
        add(durability.maxDurability, index);
    } else if (kind === "script-properties") {
        // Every pack uses the same key with its own value to detect cross-pack leakage.
        const key = "eo_phase4";
        const value = channel + "/" + index;
        if (world.getDynamicProperty(key) !== undefined) throw Error("Unexpected value from another operation");
        world.setDynamicProperty(key, value);
        if (world.getDynamicProperty(key) !== value) throw Error("Property round trip");
        world.setDynamicProperty(key, undefined);
        if (world.getDynamicProperty(key) !== undefined) throw Error("Property deletion");
        add(value.length, index);
    } else if (kind === "script-items") {
        const item = new ItemStack("minecraft:apple", index % 32 + 1);
        const copy = item.clone();
        copy.amount = 1;
        if (item.amount !== index % 32 + 1 || copy.typeId !== item.typeId || copy.amount !== 1)
            throw Error("ItemStack copy");
        add(item.amount, index);
    }
}

let pending = 0;

function emit(state) {
    console.warn(["EO_BENCH", channel, state, calls, results, failures, checksum, 0, pending].join(" "));
}

function stop(state) {
    if (timer !== undefined) system.clearRun(timer);
    timer = undefined;
    emit(state);
    generation++;
}

system.afterEvents.scriptEventReceive.subscribe(({ id, message, sourceType }) => {
    if (id !== "eobench:" + channel || sourceType !== "Server") return;
    const [verb, budgetText, ticksText] = message.trim().split(/ +/);
    if (mode === "script-properties" && (verb === "store" || verb === "verify")) {
        const key = "eo_phase4_restart";
        try {
            const prior = world.getDynamicProperty(key);
            if (verb === "store" && prior === undefined) {
                world.setDynamicProperty(key, channel);
            } else if (verb === "verify" && prior === channel) {
                world.setDynamicProperty(key, undefined);
            } else {
                throw Error("Unexpected persisted property");
            }
            console.warn("EO_PERSIST " + channel + " " + verb + " passed");
        } catch (error) {
            console.warn("EO_PERSIST " + channel + " " + verb + " failed " + error);
        }
        return;
    }
    if (verb === "stop") stop("stopped");
    if (verb === "mark" && timer !== undefined) emit("marked");
    if (verb !== "start" || timer !== undefined) return;
    const budget = Number(budgetText);
    let ticks = Number(ticksText);
    if (!Number.isInteger(budget) || budget < 1 || budget > 64 ||
        !Number.isInteger(ticks) || ticks < 1 || ticks > 76000) return;
    calls = results = failures = checksum = pending = 0;
    const current = ++generation;
    emit("started");
    timer = system.runInterval(() => {
        for (let i = 0; i < budget; i++) {
            const index = calls++;
            try {
                if (mode === "script-callback" || (mode === "script-mixed" && index % 6 === 5)) {
                    pending++;
                    system.runTimeout(() => {
                        if (generation !== current) return;
                        pending--;
                        add(index % 32 + 1, index);
                    }, 1);
                } else {
                    exercise(index);
                }
            } catch (error) {
                if (++failures === 1) console.warn(channel + " " + error);
            }
        }
        if (--ticks === 0) {
            system.clearRun(timer);
            system.runTimeout(() => {
                if (generation === current) stop("expired");
            }, 2);
        }
    });
});
