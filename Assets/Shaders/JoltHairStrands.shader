{
    "Source": "JoltHairStrands.azsl",

    "DepthStencilState": {
        "Depth": { "Enable": true, "CompareFunc": "GreaterEqual" }
    },

    "RasterState": { "CullMode": "None" },

    "ProgramSettings":
    {
        "EntryPoints":
        [
            { "name": "MainVS", "type": "Vertex" },
            { "name": "MainPS", "type": "Fragment" }
        ]
    },

    "DrawList": "auxgeom"
}
