from . import ue


class Kept:
    # Stands for an asset a send keeps as it is, known by its package path, so it is loaded only when something needs it.
    def __init__(self, path):
        self.path = path

    # Returns the asset's object path, as the engine's own objects do.
    def get_path_name(self):
        return self.path + "." + self.get_name()

    # Returns the asset's name.
    def get_name(self):
        return self.path.rsplit("/", 1)[-1]


# Returns the asset itself for a kept one, loading it, and anything else as it is.
def real(asset):
    return ue.load(asset.path) if isinstance(asset, Kept) else asset


class Assets(dict):
    # Assets by key. One that is only kept is loaded the first time its key is asked for.
    def __getitem__(self, key):
        found = dict.__getitem__(self, key)
        if isinstance(found, Kept):
            found = real(found)
            dict.__setitem__(self, key, found)
        return found

    # Returns the asset of a key, or the fallback.
    def get(self, key, fallback=None):
        return self[key] if key in self else fallback

    # Returns every key with its asset.
    def items(self):
        return [(key, self[key]) for key in self]

    # Returns every asset.
    def values(self):
        return [self[key] for key in self]


# Returns the package path of the asset of a key without loading it, or an empty text when there is none.
def path_of(assets, key):
    found = dict.get(assets, key)
    return ue.package_path(found.get_path_name()) if found is not None else ""
