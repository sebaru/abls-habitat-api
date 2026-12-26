---
description: Utilisation du JSON dans le code C
applyTo: '**/*.{c,h}'
---

Utiliser les fonctions JSON d'ABLS-LIBS plutôt que d'appeler directement json-glib.
Pour détecter un champ présent même s'il vaut `null`, utiliser `Json_get_object_as_node` plutôt que `Json_has_member`, qui exclut les valeurs nulles.
