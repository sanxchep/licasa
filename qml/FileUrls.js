.pragma library

// Absolute Linux paths are literal strings; only URLs carry percent encoding.
function isLocal(value) {
    if (value === undefined || value === null || typeof value.toString !== "function")
        return false
    const text = value.toString()
    return text.startsWith("/") || /^file:\/\//i.test(text)
}

// RFC 8089 lets a file URL name this machine "localhost"; QUrl would read that as a
// //localhost/… path, which does not exist on Linux.
function withoutLocalhost(value) {
    if (!isLocal(value))
        return value
    const text = value.toString()
    return /^file:\/\/localhost\//i.test(text) ? "file://" + text.substring(16) : value
}

function localPath(value) {
    if (!isLocal(value))
        return ""
    const text = value.toString()
    if (text.startsWith("/"))
        return text

    let encoded = text.substring(7).split(/[?#]/, 1)[0]
    if (encoded.length === 0)
        return ""
    // Match QUrl::toLocalFile for an explicit file-URL authority.
    if (!encoded.startsWith("/"))
        encoded = "//" + encoded
    try {
        return decodeURIComponent(encoded)
    } catch (error) {
        return ""
    }
}

function fromLocalPath(path) {
    if (typeof path !== "string" || !path.startsWith("/"))
        return ""
    return "file://" + path.split("/").map(encodeURIComponent).join("/")
}

function fileName(value) {
    const path = localPath(value)
    return path.substring(path.lastIndexOf("/") + 1)
}

function parts(value) {
    const path = localPath(value)
    const separator = path.lastIndexOf("/")
    const name = path.substring(separator + 1)
    const dot = name.lastIndexOf(".")
    return {
        "folder": path.substring(0, separator + 1),
        "stem": dot > 0 ? name.substring(0, dot) : name,
        "suffix": dot > 0 ? name.substring(dot + 1).toLowerCase() : ""
    }
}

function previewFirstFullResolution(value, sourcePixels, reusableWebpBase) {
    const suffix = parts(value).suffix
    if (["png", "pnm", "ppm", "pgm", "pbm"].indexOf(suffix) >= 0)
        return true
    // The simple WebP decoder can hand one admitted full raster to promotion. A
    // second reader beside it would only slow the preview down.
    if (suffix === "webp")
        return reusableWebpBase === true && sourcePixels <= 400 * 1024 * 1024 / 4
    // Match the provider's admitted 25 MP / 512 MiB four-byte base handoff.
    return (suffix === "svg" || suffix === "svgz" || suffix === "xpm")
        && sourcePixels >= 25000000 && sourcePixels <= 512 * 1024 * 1024 / 4
}

function queryValue(value, name) {
    const text = String(value)
    const question = text.indexOf("?")
    if (question < 0)
        return ""
    const entries = text.substring(question + 1).split("#", 1)[0].split("&")
    for (let index = 0; index < entries.length; ++index) {
        const separator = entries[index].indexOf("=")
        if (separator < 0)
            continue
        if (entries[index].substring(0, separator) === name) {
            try {
                return decodeURIComponent(entries[index].substring(separator + 1))
            } catch (error) {
                return ""
            }
        }
    }
    return ""
}

function presentedParallelPairId(value) {
    if (queryValue(value, "licasa_stage") !== "preview"
            || queryValue(value, "licasa_parallel") !== "preview")
        return ""
    return queryValue(value, "licasa_pair")
}

function suggestedCopy(value, label, suffix) {
    const source = parts(value)
    if (source.stem.length === 0 || suffix.length === 0)
        return ""
    return fromLocalPath(source.folder + source.stem + "-" + label + "." + suffix)
}

function suggestedEditedCopy(value, format, writableFilters) {
    const source = parts(value)
    let suffix = ["jpg", "jpeg", "png", "webp"].indexOf(source.suffix) >= 0
        ? source.suffix : "png"
    if (source.suffix && writableFilters) {
        for (let index = 0; index < writableFilters.length; ++index) {
            if (String(writableFilters[index]).split(/[\s()]+/).indexOf("*." + source.suffix) >= 0) {
                suffix = source.suffix
                break
            }
        }
    }
    if (format === "jpeg")
        suffix = "jpg"
    else if (["png", "webp", "tiff", "bmp", "ico", "cur", "icns", "pbm", "pgm", "ppm", "wbmp", "xbm", "xpm"].indexOf(format) >= 0)
        suffix = format
    return suggestedCopy(value, "edited", suffix)
}
