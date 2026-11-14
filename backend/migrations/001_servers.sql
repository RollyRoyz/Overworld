CREATE TABLE servers (
  name text PRIMARY KEY CHECK (name ~ '^[a-z0-9_-]{1,32}$'),
  port integer UNIQUE NOT NULL CHECK (port BETWEEN 25565 AND 25574),
  heap integer NOT NULL CHECK (heap BETWEEN 512 AND 8192)
);
