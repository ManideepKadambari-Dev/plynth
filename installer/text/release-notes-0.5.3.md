## Changes

- The Unreal Engine link keeps one master material and a fixed list of static switches, each with a written reason. The link report shows how many shader permutations a send uses (`shader_permutations`), and the self check `shader_budget` fails when a switch or a master is added without a reason. No material looks different.
