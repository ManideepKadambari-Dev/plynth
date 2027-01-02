import sys
import types


# A stand-in for the engine's python module, only for these plain tests. It records what a graph build does.
class Expression:
    # Makes an expression that remembers the properties set on it.
    def __init__(self):
        self.properties = {}

    # Remembers a property.
    def set_editor_property(self, name, value, notify=None):
        self.properties[name] = value

    # Returns a remembered property.
    def get_editor_property(self, name):
        return self.properties.get(name)

    # Accepts the material function the engine call takes.
    def set_material_function(self, function):
        self.properties["material_function"] = function


class Recorder:
    # Starts with nothing made and nothing connected.
    def __init__(self):
        self.made = []
        self.links = []
        self.outputs = {}
        self.functions_exist = True
        self.refuse = set()


RECORDER = Recorder()


class LinearColor:
    # Holds four numbers.
    def __init__(self, red=0.0, green=0.0, blue=0.0, alpha=1.0):
        self.values = (red, green, blue, alpha)


class MaterialEditingLibrary:
    # Makes an expression of a class and remembers it.
    @staticmethod
    def create_material_expression(material, expression_class, x, y):
        made = expression_class()
        RECORDER.made.append(made)
        return made

    # Remembers a link, unless the test refused its target input.
    @staticmethod
    def connect_material_expressions(source, output, target, target_input):
        if target_input in RECORDER.refuse:
            return False
        RECORDER.links.append((source, output, target, target_input))
        return True

    # Remembers which expression feeds a material output.
    @staticmethod
    def connect_material_property(source, output, prop):
        RECORDER.outputs[prop] = source
        return True

    @staticmethod
    def delete_all_material_expressions(material):
        pass

    @staticmethod
    def layout_material_expressions(material):
        pass

    @staticmethod
    def recompile_material(material):
        pass


class EnumStandIn:
    # Names an enum so a value reads as Enum.VALUE.
    def __init__(self, name):
        self.name = name

    # Returns the value text for a member name.
    def __getattr__(self, item):
        return "%s.%s" % (self.name, item)


ENUMS = ("BlendMode", "MaterialShadingModel", "RefractionMode", "TranslucencyLightingMode", "MaterialSamplerType",
         "TextureCompressionSettings", "TextureGroup", "MaterialProperty", "CollisionTraceFlag", "AttachmentRule",
         "PropertyAccessChangeNotifyMode")


# Returns a function object, or None when the test says the engine does not have it.
def load_object(outer, path):
    return object() if RECORDER.functions_exist else None


class Plain:
    # Holds whatever values a struct of the engine is made with.
    def __init__(self, *args, **values):
        self.args = args
        self.values = values

    # Remembers a property, as a struct of the engine does.
    def set_editor_property(self, name, value, notify=None):
        self.values[name] = value

    # Returns a remembered property.
    def get_editor_property(self, name):
        if name not in self.values:
            raise AttributeError(name)
        return self.values[name]


# Makes any engine class a test asks for, named like it, so class lookups work.
def module_getattr(name):
    if name.startswith("__"):
        raise AttributeError(name)
    if name in ENUMS:
        return EnumStandIn(name)
    base = Expression if name.startswith("MaterialExpression") else Plain
    return type(name, (base,), {})


class Vector:
    # Holds three numbers.
    def __init__(self, x=0.0, y=0.0, z=0.0):
        self.x, self.y, self.z = x, y, z


class Rotator:
    # Holds a roll, a pitch and a yaw, in the order the engine's Python class takes them.
    def __init__(self, roll=0.0, pitch=0.0, yaw=0.0):
        self.roll, self.pitch, self.yaw = roll, pitch, yaw


class Transform:
    # Holds a location, a rotation and a scale.
    def __init__(self, location=None, rotation=None, scale=None):
        self.location, self.rotation, self.scale = location, rotation, scale


class AddNewSubobjectParams:
    # Holds whatever the call is given.
    def __init__(self, **values):
        self.values = values


# Puts the stand-in in place of the engine's module and returns it. A second call returns the one already there,
# so every test file and every module of the engine code sees the same stand-in.
def install():
    existing = sys.modules.get("unreal")
    if existing is not None and getattr(existing, "PLYNTH_STAND_IN", False):
        return existing
    module = types.ModuleType("unreal")
    module.PLYNTH_STAND_IN = True
    module.__getattr__ = module_getattr
    module.LinearColor = LinearColor
    module.MaterialEditingLibrary = MaterialEditingLibrary
    module.load_object = load_object
    module.Vector = Vector
    module.Rotator = Rotator
    module.Transform = Transform
    module.Name = str
    module.AddNewSubobjectParams = AddNewSubobjectParams
    module.ScopedEditorTransaction = None
    sys.modules["unreal"] = module
    return module
