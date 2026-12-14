# Seguridad

## Cómo informar de un fallo

Si encuentras una vulnerabilidad en plumemu (por ejemplo, una ROM, un ZIP, un estado guardado o una
respuesta de red que bloquee o comprometa el programa), **no abras un issue público**. Usa
[«Report a vulnerability»](../../security/advisories/new) en la pestaña Security del repositorio, con
los pasos para reproducirlo y, si puedes, el fichero que lo provoca.

## Comprobar una descarga

Cada release publica, junto al instalador de Windows y la AppImage de Linux, un fichero `.sha256`.
Los instaladores no están firmados, así que compara la suma antes de ejecutarlos:

```sh
sha256sum -c plumemu-*.AppImage.sha256        # Linux
Get-FileHash .\plumemu-setup.exe -Algorithm SHA256   # Windows: compara con el .sha256
```

## Servidor MCP

`plumemu-mcp` puede leer y escribir cualquier ruta del usuario salvo que se limite con `--root`.
Véase `docs/mcp.md`.
