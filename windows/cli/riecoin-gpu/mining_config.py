"""Select one mining profile from one user-editable configuration snapshot."""
import json
import math
from pathlib import Path


def strip_line_comments(text):
    """Mask only // outside JSON strings; retain offsets and line endings."""
    result = list(text)
    quoted = escaped = False
    index = 0
    while index < len(text):
        character = text[index]
        if quoted:
            if escaped:
                escaped = False
            elif character == '\\':
                escaped = True
            elif character == '"':
                quoted = False
        elif character == '"':
            quoted = True
        elif text[index:index+2] == '//':
            while index < len(text) and text[index] not in '\r\n':
                result[index] = ' '
                index += 1
            continue
        index += 1
    return ''.join(result)


def unique_object(pairs):
    value = {}
    for key, item in pairs:
        if key in value:
            raise ValueError('Duplicate JSON field: '+key)
        value[key] = item
    return value


def invalid_constant(_value):
    raise ValueError('Configuration must use strict JSON; non-finite numbers are not supported')


def finite_float(text):
    value = float(text)
    if not math.isfinite(value):
        return invalid_constant(text)
    return value


def read_document(path):
    """Read JSON plus line comments, not JSON5 or backend/protocol JSON."""
    with Path(path).open(encoding='utf-8-sig', newline='') as stream:
        return json.loads(strip_line_comments(stream.read()),
                          object_pairs_hook=unique_object, parse_constant=invalid_constant,
                          parse_float=finite_float)


def read_profile(path, mode):
    """Never combine accounts, follow credential files, or modify the input."""
    if mode not in ('pool', 'solo'):
        raise ValueError('Mining mode must be pool or solo')
    document = read_document(path)
    if not isinstance(document, dict):
        raise ValueError('Mining configuration must be a JSON object')
    if document.get('schema') == 'horizon-riecoin-config-v1':
        unknown = set(document) - {'schema', '_help', 'cpu_ifma', 'cpu', 'gpu', 'pool', 'solo'}
        if unknown:
            raise ValueError('Unknown configuration field(s): '+', '.join(sorted(unknown)))
        # Read-only compatibility: old private documentation is inert.
        # No public template ships _help, and it never enters the profile.
        selected = document.get(mode)
        if not isinstance(selected, dict):
            raise ValueError('config.json must contain the selected pool or solo section')
        profile = dict(selected)
        profile['schema'] = ('riecoin-pool-config-v1' if mode == 'pool'
                             else 'horizon-riecoin-wallet-v1')
        for key in ('cpu_ifma', 'cpu', 'gpu'):
            if key in document:
                profile[key] = document[key]
    else:
        # An explicit old private profile remains readable; no such extra file
        # is shipped or created for the user. It must contain its own account.
        profile = dict(document)
        expected = ('riecoin-pool-config-v1' if mode == 'pool'
                    else 'horizon-riecoin-wallet-v1')
        if profile.get('schema') != expected:
            raise ValueError('Configuration schema does not match the selected mining mode')
        profile.pop('_help', None)
    if 'credential_source' in profile:
        raise ValueError('Put credentials directly in config.json; credential files are not supported')
    if type(profile.get('network_mining_enabled')) is not bool:
        raise ValueError('network_mining_enabled must be true or false in the selected section')
    return profile
