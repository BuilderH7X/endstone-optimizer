import { ScriptEventSource, system, world } from "@minecraft/server";

const areaId = "eo_persistence_probe";
let pending = false;

async function inspect(message) {
    const [operation, ...args] = message.split(" ");
    const coordinates = args.map(Number);
    if (!coordinates.every(value => Number.isInteger(value) && value >= -65536 && value <= 65536)) {
        throw new Error("Invalid fixture coordinate");
    }
    const dimension = world.getDimension("overworld");
    const manager = world.tickingAreaManager;
    if (operation === "sample" && coordinates.length === 2) {
        const [x, z] = coordinates;
        return {
            loaded: dimension.isChunkLoaded({ x, y: 64, z }),
            blocks: [-64, -48, 0, 64].map(y => dimension.getBlock({ x, y, z })?.typeId ?? null),
        };
    }
    if (operation === "remove" && coordinates.length === 0) {
        manager.removeTickingArea(areaId);
        return { active: manager.hasTickingArea(areaId) };
    }
    if (operation !== "add" || coordinates.length !== 4 || manager.hasTickingArea(areaId)) {
        throw new Error("Invalid or overlapping fixture request");
    }
    const [x1, z1, x2, z2] = coordinates;
    const from = { x: x1, y: 64, z: z1 };
    const to = { x: x2, y: 64, z: z2 };
    const options = { dimension, from, to };
    if (x1 > x2 || z1 > z2 || (1 + Math.floor((x2 - x1) / 16)) * (1 + Math.floor((z2 - z1) / 16)) > 100
        || !manager.hasCapacity(options)) {
        throw new Error("Fixture ticking area exceeds its bound");
    }
    const began = system.currentTick;
    await manager.createTickingArea(areaId, options);
    const area = manager.getTickingArea(areaId);
    return { fullyLoaded: area?.isFullyLoaded ?? false, count: area?.chunkCount ?? 0, ticks: system.currentTick - began };
}

system.afterEvents.scriptEventReceive.subscribe(event => {
    if (event.id !== "eo:persistence" || event.sourceType !== ScriptEventSource.Server || world.getAllPlayers().length) {
        return;
    }
    if (pending) {
        console.warn("EO_PERSISTENCE_ERROR request pending");
        return;
    }
    pending = true;
    inspect(event.message).then(result => console.warn("EO_PERSISTENCE_RESULT " + JSON.stringify(result)))
        .catch(error => console.warn("EO_PERSISTENCE_ERROR " + String(error)))
        .finally(() => { pending = false; });
});
