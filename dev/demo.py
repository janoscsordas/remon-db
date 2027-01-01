"""Writes the demo shop that dev/shots.sh renders: python3 dev/demo.py shop.db"""
import os, random, sqlite3, sys

path = sys.argv[1]
if os.path.exists(path):
    sys.exit(f"{path} already exists")
random.seed(4)
db = sqlite3.connect(path)
db.executescript("""
create table customers(id integer primary key, name text not null, email text unique, city text, credit real, joined text default current_timestamp, notes text);
create table products(id integer primary key, sku text not null unique, title text not null, price real not null, stock integer default 0);
create table orders(id integer primary key, customer_id integer not null references customers(id) on delete cascade, placed_at text not null, status text not null default 'new', total real);
create table order_items(order_id integer references orders(id), product_id integer references products(id), quantity integer not null, price real, primary key(order_id, product_id));
create table log(at text, message text);
create index orders_by_customer on orders(customer_id, placed_at);
create view big_orders as select o.id, c.name, o.total from orders o join customers c on c.id = o.customer_id where o.total > 400;
""")
first = "Mika Aoi Noor Jules Sam Ines Tariq Lena Oskar Yuki Priya Mateo".split()
last = "Tanaka Berg Okafor Silva Novak Haddad Lindqvist Moreau Ito Kovacs".split()
cities = "Kyoto Bergen Lagos Porto Brno Budapest Malmö Lyon Sapporo".split()
day = lambda: f"2026-{random.randint(1, 12):02}-{random.randint(1, 28):02}"
for i in range(1, 641):
    name = f"{random.choice(first)} {random.choice(last)}"
    email = None if i % 9 == 0 else f"{name.lower().replace(' ', '.')}{i}@example.com"
    notes = None if i % 4 else "Prefers email.\nCall after 14:00."
    db.execute("insert into customers values(?,?,?,?,?,?,?)", (i, name, email, random.choice(cities), round(random.uniform(0, 900), 2), day(), notes))
for i in range(1, 61):
    title = f"{random.choice(['Lemon', 'Yuzu', 'Citron', 'Lime'])} {random.choice(['press', 'crate', 'syrup', 'soap', 'zester'])}"
    db.execute("insert into products values(?,?,?,?,?)", (i, f"SKU-{i:04}", title, round(random.uniform(2, 90), 2), random.randint(0, 400)))
for i in range(1, 2501):
    db.execute("insert into orders values(?,?,?,?,?)", (i, random.randint(1, 640), day(), random.choice(["new", "paid", "shipped", "returned"]), round(random.uniform(5, 600), 2)))
    for product in random.sample(range(1, 61), 2):
        db.execute("insert into order_items values(?,?,?,?)", (i, product, random.randint(1, 5), 9.5))
db.commit()
